import ARKit
import Combine
import Foundation
import SceneKit
import simd
import UIKit

/// Drives the LiDAR room scan: paints the ARKit scene mesh as the coverage cue, tracks which viewing
/// directions have been swept, and records both a video (for today's upload path) and an **export
/// bundle** (frames + poses + LiDAR points) that lets the server skip COLMAP SfM (recon.arkit_to_colmap).
///
/// Runs its ARSession delegate on the main queue so per-frame work can touch the coverage model, the
/// SceneKit mesh nodes, and `@Published` state without cross-thread hazards.
final class RoomCaptureController: NSObject, ObservableObject, ARSessionDelegate {
    @Published var isRecording = false
    @Published var coverage: Double = 0
    @Published var coveredCount = 0
    @Published var totalCount = 0
    @Published var isComplete = false
    @Published var frameCount = 0
    @Published var hasLiDAR = true
    @Published var trackingMessage = "Move slowly to fill the mesh — cover every wall and corner."
    @Published var motionNudge: String?
    @Published var gapScreen: CGPoint?
    @Published var gapOnScreen = false

    private var coverageModel = RoomCoverageModel()
    private let recorder = ARFrameRecorder()
    private var export: CaptureExport?
    private weak var sceneView: ARSCNView?
    private var meshNodes: [UUID: SCNNode] = [:]

    private var pendingRecordStart = false
    private var lastKeyPos: SIMD3<Float>?
    private var lastKeyFwd: SIMD3<Float>?
    private var framesSincePoints = 0
    private var lastCamPos: SIMD3<Float>?
    private var lastStamp: TimeInterval?

    // Save a keyframe once the camera has moved / turned enough — good baseline, no near-duplicates.
    // Kept fairly wide (a room scan pans constantly): a tight gate produced ~1100 redundant frames,
    // which bloats the upload and under-trains msplat. These + the hard cap keep it to a few hundred.
    private let keyMoveThreshold: Float = 0.15          // metres
    private let keyTurnThresholdRad: Float = 20 * .pi / 180
    private let maxKeyframes = 250
    private let pointsEveryNKeyframes = 8

    // MARK: - Wiring

    func attach(to view: ARSCNView) {
        sceneView = view
        view.session.delegate = self          // we own the session delegate → manage mesh nodes ourselves
        view.session.delegateQueue = .main
        view.automaticallyUpdatesLighting = true
        view.rendersMotionBlur = false

        let config = ARWorldTrackingConfiguration()
        config.worldAlignment = .gravity
        hasLiDAR = ARWorldTrackingConfiguration.supportsSceneReconstruction(.mesh)
        if hasLiDAR { config.sceneReconstruction = .mesh }
        if ARWorldTrackingConfiguration.supportsFrameSemantics(.sceneDepth) {
            config.frameSemantics.insert(.sceneDepth)
        }
        view.session.run(config, options: [.resetTracking, .removeExistingAnchors])

        coverageModel = RoomCoverageModel()
        totalCount = coverageModel.totalCount
        export = CaptureExport(root: Self.newBundleURL())
        pendingRecordStart = true          // start recording as the scan begins
    }

    func pause() { sceneView?.session.pause() }

    /// Finish: finalise the video and the export bundle. Hands back the video (for the existing upload)
    /// and the bundle dir (for the SfM-free path), on the main queue.
    func finish(completion: @escaping (_ video: URL?, _ bundle: URL?) -> Void) {
        isRecording = false
        let bundle = export?.finish()
        Task {
            let video = try? await recorder.finish()
            await MainActor.run { completion(video, bundle) }
        }
    }

    func cancel() {
        recorder.cancel()
        isRecording = false
        pause()
    }

    // MARK: - ARSessionDelegate

    func session(_ session: ARSession, didUpdate frame: ARFrame) {
        if pendingRecordStart { startRecorder(with: frame) }
        if isRecording { recorder.append(pixelBuffer: frame.capturedImage, timestamp: frame.timestamp) }

        let t = frame.camera.transform
        let camPos = simd_make_float3(t.columns.3)
        let forward = -simd_make_float3(t.columns.2)     // camera looks down -Z

        if let flipped = coverageModel.ingest(forward: forward) {
            _ = flipped
            coverage = coverageModel.coverage
            coveredCount = coverageModel.coveredCount
            isComplete = coverageModel.isComplete
        }

        updateMotionNudge(camPos: camPos, stamp: frame.timestamp, tracking: frame.camera.trackingState)
        maybeSaveKeyframe(frame: frame, camPos: camPos, forward: forward)
        updateGapArrow(forward: forward)
    }

    func session(_ session: ARSession, didFailWithError error: Error) {
        trackingMessage = "AR error: \(error.localizedDescription)"
    }

    // MARK: - Keyframe + point capture

    private func startRecorder(with frame: ARFrame) {
        let buf = frame.capturedImage
        do {
            try recorder.start(width: CVPixelBufferGetWidth(buf), height: CVPixelBufferGetHeight(buf))
            isRecording = true
        } catch { trackingMessage = error.localizedDescription }
        pendingRecordStart = false
    }

    private func maybeSaveKeyframe(frame: ARFrame, camPos: SIMD3<Float>, forward: SIMD3<Float>) {
        guard (export?.frameCount ?? 0) < maxKeyframes else { return }   // bound the upload/training cost
        let moved = lastKeyPos.map { length(camPos - $0) >= keyMoveThreshold } ?? true
        let turned = lastKeyFwd.map { simd_dot(normalize(forward), normalize($0)) < cos(keyTurnThresholdRad) } ?? true
        guard moved || turned else { return }
        lastKeyPos = camPos; lastKeyFwd = forward

        export?.addFrame(pixelBuffer: frame.capturedImage, camera: frame.camera)
        frameCount = export?.frameCount ?? 0

        framesSincePoints += 1
        if framesSincePoints >= pointsEveryNKeyframes {
            framesSincePoints = 0
            if let depth = frame.sceneDepth {
                let (pts, cols) = Self.unproject(depth: depth, camera: frame.camera, stride: 6)
                export?.addPoints(pts, cols)
            }
        }
    }

    /// Unproject a LiDAR depth map to metric world points. `stride` downsamples the depth image.
    private static func unproject(depth: ARDepthData, camera: ARCamera,
                                  stride: Int) -> ([SIMD3<Float>], [SIMD3<UInt8>]) {
        let dmap = depth.depthMap
        let w = CVPixelBufferGetWidth(dmap), h = CVPixelBufferGetHeight(dmap)
        CVPixelBufferLockBaseAddress(dmap, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(dmap, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddress(dmap) else { return ([], []) }
        let rowBytes = CVPixelBufferGetBytesPerRow(dmap)

        // confidence (optional): keep medium/high only
        var conf: UnsafeMutablePointer<UInt8>?
        var confRow = 0
        if let cmap = depth.confidenceMap {
            CVPixelBufferLockBaseAddress(cmap, .readOnly)
            confRow = CVPixelBufferGetBytesPerRow(cmap)
            conf = CVPixelBufferGetBaseAddress(cmap).map { $0.assumingMemoryBound(to: UInt8.self) }
        }
        defer { if depth.confidenceMap != nil { CVPixelBufferUnlockBaseAddress(depth.confidenceMap!, .readOnly) } }

        // intrinsics are for imageResolution; scale to the depth map size
        let k = camera.intrinsics
        let res = camera.imageResolution
        let sx = Float(w) / Float(res.width), sy = Float(h) / Float(res.height)
        let fx = k.columns.0.x * sx, fy = k.columns.1.y * sy
        let cx = k.columns.2.x * sx, cy = k.columns.2.y * sy
        let T = camera.transform

        var pts: [SIMD3<Float>] = []
        var cols: [SIMD3<UInt8>] = []
        pts.reserveCapacity((w / stride) * (h / stride))
        for v in Swift.stride(from: 0, to: h, by: stride) {
            let drow = base.advanced(by: v * rowBytes).assumingMemoryBound(to: Float32.self)
            let crow = conf?.advanced(by: v * confRow)
            for u in Swift.stride(from: 0, to: w, by: stride) {
                if let crow, crow[u] == 0 { continue }         // drop low-confidence
                let d = drow[u]
                guard d.isFinite, d > 0.1, d < 6.0 else { continue }
                // ARKit camera: +X right, +Y up, -Z forward; image y is down → flip y.
                let local = SIMD4<Float>((Float(u) - cx) / fx * d, -(Float(v) - cy) / fy * d, -d, 1)
                let world = T * local
                pts.append(SIMD3<Float>(world.x, world.y, world.z))
                cols.append(SIMD3<UInt8>(180, 180, 180))
            }
        }
        return (pts, cols)
    }

    // MARK: - HUD

    private func updateGapArrow(forward: SIMD3<Float>) {
        guard let view = sceneView, let cam = view.session.currentFrame?.camera else { gapScreen = nil; return }
        guard let gapDir = coverageModel.nearestGapDirection(forward: forward) else { gapScreen = nil; return }
        // place a virtual target a few metres along the gap direction from the camera and project it
        let camPos = simd_make_float3(cam.transform.columns.3)
        let world = camPos + gapDir * 2.5
        let p = view.projectPoint(SCNVector3(world.x, world.y, world.z))
        gapOnScreen = p.z < 1.0
        gapScreen = CGPoint(x: CGFloat(p.x), y: CGFloat(p.y))
    }

    private func updateMotionNudge(camPos: SIMD3<Float>, stamp: TimeInterval, tracking: ARCamera.TrackingState) {
        defer { lastCamPos = camPos; lastStamp = stamp }
        if case .limited = tracking { motionNudge = "Hold steady — tracking is recovering"; return }
        guard let lp = lastCamPos, let ls = lastStamp else { motionNudge = nil; return }
        let dt = stamp - ls
        guard dt > 1e-3 else { return }
        motionNudge = Double(length(camPos - lp)) / dt > 0.6 ? "Move slower for a clean scan" : nil
    }

    // MARK: - Scene mesh painting (managed via ARSessionDelegate anchor callbacks)
    //
    // Because we set `session.delegate = self` (for per-frame recording), ARSCNView no longer
    // auto-creates nodes for anchors — so `renderer(nodeFor:)` never fires. We therefore build the
    // mesh nodes ourselves here: one SceneKit node per ARMeshAnchor, placed at the anchor's transform,
    // its geometry rebuilt as the anchor grows.

    func session(_ session: ARSession, didAdd anchors: [ARAnchor]) {
        guard let view = sceneView else { return }
        for case let mesh as ARMeshAnchor in anchors {
            let node = SCNNode(geometry: Self.geometry(from: mesh.geometry))
            node.simdTransform = mesh.transform
            view.scene.rootNode.addChildNode(node)
            meshNodes[mesh.identifier] = node
        }
    }

    func session(_ session: ARSession, didUpdate anchors: [ARAnchor]) {
        for case let mesh as ARMeshAnchor in anchors {
            guard let node = meshNodes[mesh.identifier] else { continue }
            node.geometry = Self.geometry(from: mesh.geometry)
            node.simdTransform = mesh.transform
        }
    }

    func session(_ session: ARSession, didRemove anchors: [ARAnchor]) {
        for a in anchors {
            meshNodes[a.identifier]?.removeFromParentNode()
            meshNodes[a.identifier] = nil
        }
    }

    /// Build a translucent "painted" SceneKit geometry from an ARKit mesh anchor. Face indices are
    /// copied (not `bytesNoCopy`) since ARKit may recycle the anchor's buffers after this returns.
    private static func geometry(from mesh: ARMeshGeometry) -> SCNGeometry {
        let verts = mesh.vertices
        let vertexSource = SCNGeometrySource(
            buffer: verts.buffer, vertexFormat: verts.format, semantic: .vertex,
            vertexCount: verts.count, dataOffset: verts.offset, dataStride: verts.stride)

        let faces = mesh.faces
        let data = Data(bytes: faces.buffer.contents(), count: faces.buffer.length)
        let element = SCNGeometryElement(
            data: data, primitiveType: .triangles,
            primitiveCount: faces.count, bytesPerIndex: faces.bytesPerIndex)

        let g = SCNGeometry(sources: [vertexSource], elements: [element])
        // Bright green wireframe — the classic LiDAR-scan look, clearly visible over any real surface.
        let green = UIColor(red: 0.30, green: 0.95, blue: 0.45, alpha: 1.0)
        let m = SCNMaterial()
        m.lightingModel = .constant
        m.fillMode = .lines
        m.diffuse.contents = green
        m.emission.contents = green
        m.isDoubleSided = true
        g.materials = [m]
        return g
    }

    private static func newBundleURL() -> URL {
        let root = URL.documentsDirectory.appending(path: "RoomScans")
        try? FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        return root.appending(path: "scan-\(Int(Date().timeIntervalSince1970))-\(UUID().uuidString.prefix(6))")
    }
}
