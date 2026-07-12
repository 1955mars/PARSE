import ARKit
import Combine
import Foundation
import SceneKit
import simd
import UIKit

/// Bridges ARKit → coverage guidance → video recording, and publishes the state the HUD renders.
///
/// Runs its `ARSession` delegate on the main queue so per-frame handling can touch the coverage model,
/// the SceneKit dome, and `@Published` state without cross-thread hazards. At our cadence the cost is
/// negligible, and it keeps the concurrency story trivial.
final class GuidedCaptureController: NSObject, ObservableObject, ARSessionDelegate {
    // HUD state
    @Published var placed = false
    @Published var isRecording = false
    @Published var coverage: Double = 0            // 0…1
    @Published var capturedCount = 0
    @Published var totalCount = 0
    @Published var isComplete = false
    @Published var trackingMessage = "Point at the object, then tap to place the guide and start recording."
    @Published var motionNudge: String?            // "Move slower", etc. — nil when fine
    /// Where on screen to point the guidance arrow (view-point coordinates), and whether that target
    /// is currently in front of the camera (on-screen) or behind (edge arrow).
    @Published var waypointScreen: CGPoint?
    @Published var waypointOnScreen = false

    /// Radius of the visual dome around the target (metres) — a HUD guide, not physically scaled.
    private let domeRadius: Float = 0.6

    private var coverageModel = CoverageModel()
    private let recorder = ARFrameRecorder()
    private weak var sceneView: ARSCNView?

    private var cellNodes: [Int: SCNNode] = [:]
    private var targetNode: SCNNode?
    private var pendingRecordStart = false

    private var lastCamPos: SIMD3<Float>?
    private var lastTimestamp: TimeInterval?

    // MARK: - Wiring

    /// Attach the AR view, start world tracking, and reset all state.
    func attach(to view: ARSCNView) {
        sceneView = view
        view.session.delegate = self
        view.session.delegateQueue = .main
        view.automaticallyUpdatesLighting = true

        let config = ARWorldTrackingConfiguration()
        config.worldAlignment = .gravity            // +Y is up, so the dome's elevation bands are stable
        config.planeDetection = [.horizontal]
        view.session.run(config, options: [.resetTracking, .removeExistingAnchors])

        resetState()
    }

    func pause() {
        sceneView?.session.pause()
    }

    private func resetState() {
        coverageModel = CoverageModel()
        placed = false
        isRecording = false
        pendingRecordStart = false
        coverage = 0
        capturedCount = 0
        totalCount = coverageModel.totalCount
        isComplete = false
        motionNudge = nil
        waypointScreen = nil
        lastCamPos = nil
        lastTimestamp = nil
        clearDome()
    }

    // MARK: - User actions

    /// Place the capture guide from a screen tap: raycast onto a real surface, else drop it ~1 m ahead.
    func placeGuide(atViewPoint p: CGPoint) {
        guard let view = sceneView, let frame = view.session.currentFrame else { return }
        var world: SIMD3<Float>
        if let query = view.raycastQuery(from: p, allowing: .estimatedPlane, alignment: .any),
           let hit = view.session.raycast(query).first {
            world = simd_make_float3(hit.worldTransform.columns.3)
        } else {
            let t = frame.camera.transform
            let camPos = simd_make_float3(t.columns.3)
            let forward = -simd_make_float3(t.columns.2)   // camera looks down −Z
            world = camPos + normalize(forward) * 1.0
        }
        coverageModel.place(at: world)
        placed = true
        isComplete = false
        coverage = 0
        capturedCount = 0
        buildDome(at: world)
        trackingMessage = "Recording — slowly orbit the object to fill the rings."
        // Start recording the moment the guide is placed, so the whole orbit is captured. Coverage
        // and recording are one action: you record *while* filling the dome, not after.
        startRecording()
    }

    func startRecording() {
        guard placed, !isRecording else { return }
        pendingRecordStart = true    // deferred to next frame, where we know the buffer size
    }

    /// Stop and finalise the recording; hands back the finished `.mp4` (or an error) on the main queue.
    func stopRecording(completion: @escaping (Result<URL, Error>) -> Void) {
        guard isRecording else { return }
        isRecording = false
        Task {
            do {
                let url = try await recorder.finish()
                await MainActor.run { completion(.success(url)) }
            } catch {
                await MainActor.run { completion(.failure(error)) }
            }
        }
    }

    func cancel() {
        recorder.cancel()
        isRecording = false
        pause()
    }

    // MARK: - ARSessionDelegate

    func session(_ session: ARSession, didUpdate frame: ARFrame) {
        updateTrackingMessage(frame.camera.trackingState)

        if pendingRecordStart {
            startRecorderIfPossible(with: frame)
        }
        if isRecording {
            recorder.append(pixelBuffer: frame.capturedImage, timestamp: frame.timestamp)
        }
        guard placed else { return }

        let t = frame.camera.transform
        let camPos = simd_make_float3(t.columns.3)

        updateMotionNudge(camPos: camPos, timestamp: frame.timestamp,
                          tracking: frame.camera.trackingState)

        if let flipped = coverageModel.ingest(cameraPosition: camPos) {
            markCaptured(cellId: flipped)
        }
        coverage = coverageModel.coverage
        capturedCount = coverageModel.capturedCount
        isComplete = coverageModel.isComplete

        updateGuidance(camPos: camPos)
    }

    func session(_ session: ARSession, didFailWithError error: Error) {
        trackingMessage = "AR session error: \(error.localizedDescription)"
    }

    // MARK: - Recording lifecycle

    private func startRecorderIfPossible(with frame: ARFrame) {
        let buf = frame.capturedImage
        let w = CVPixelBufferGetWidth(buf)
        let h = CVPixelBufferGetHeight(buf)
        do {
            try recorder.start(width: w, height: h)
            isRecording = true
        } catch {
            trackingMessage = error.localizedDescription
        }
        pendingRecordStart = false
    }

    // MARK: - Guidance

    private func updateGuidance(camPos: SIMD3<Float>) {
        guard let view = sceneView else { return }
        let r = max(0.3, min(2.0, length(camPos - (coverageModel.target ?? camPos))))
        guard let wp = coverageModel.nextWaypoint(cameraPosition: camPos, radius: r) else {
            waypointScreen = nil
            return
        }
        let projected = view.projectPoint(SCNVector3(wp.x, wp.y, wp.z))
        // SceneKit's projectPoint z ∈ [0,1] for points in front of the camera; ≥1 (or clamped) behind.
        let onScreen = projected.z < 1.0
        waypointOnScreen = onScreen
        waypointScreen = CGPoint(x: CGFloat(projected.x), y: CGFloat(projected.y))
    }

    private func updateMotionNudge(camPos: SIMD3<Float>, timestamp: TimeInterval,
                                   tracking: ARCamera.TrackingState) {
        defer { lastCamPos = camPos; lastTimestamp = timestamp }
        if case .limited = tracking {
            motionNudge = "Hold steady — tracking is recovering"
            return
        }
        guard let lp = lastCamPos, let lt = lastTimestamp else { motionNudge = nil; return }
        let dt = timestamp - lt
        guard dt > 1e-3 else { return }
        let speed = Double(length(camPos - lp)) / dt      // m/s
        motionNudge = speed > 0.6 ? "Move slower for sharp frames" : nil
    }

    private func updateTrackingMessage(_ state: ARCamera.TrackingState) {
        guard placed else { return }
        switch state {
        case .normal:
            trackingMessage = isComplete
                ? "Coverage complete — tap Done."
                : "Slowly orbit the object. Fill the glowing rings."
        case .limited(.excessiveMotion):
            trackingMessage = "Slow down — too much motion."
        case .limited(.insufficientFeatures):
            trackingMessage = "Point at a more textured area."
        case .limited(.initializing):
            trackingMessage = "Starting up — move the phone gently."
        case .limited:
            trackingMessage = "Tracking limited — move slowly."
        case .notAvailable:
            trackingMessage = "Tracking unavailable."
        }
    }

    // MARK: - Dome rendering

    private func buildDome(at center: SIMD3<Float>) {
        guard let view = sceneView else { return }
        clearDome()

        // Centre marker.
        let marker = SCNNode(geometry: SCNSphere(radius: 0.02))
        marker.geometry?.firstMaterial?.diffuse.contents = UIColor.white
        marker.geometry?.firstMaterial?.lightingModel = .constant
        marker.position = SCNVector3(center.x, center.y, center.z)
        view.scene.rootNode.addChildNode(marker)
        targetNode = marker

        for cell in coverageModel.cells {
            let pos = center + cell.direction * domeRadius
            let node = SCNNode(geometry: SCNSphere(radius: 0.03))
            let m = node.geometry!.firstMaterial!
            m.lightingModel = .constant
            m.diffuse.contents = Self.missingColor
            m.emission.contents = Self.missingColor
            m.transparency = 0.85
            node.position = SCNVector3(pos.x, pos.y, pos.z)
            view.scene.rootNode.addChildNode(node)
            cellNodes[cell.id] = node
        }
    }

    private func markCaptured(cellId: Int) {
        guard let node = cellNodes[cellId], let m = node.geometry?.firstMaterial else { return }
        SCNTransaction.begin()
        SCNTransaction.animationDuration = 0.25
        m.diffuse.contents = Self.capturedColor
        m.emission.contents = Self.capturedColor
        m.transparency = 0.45
        node.scale = SCNVector3(0.7, 0.7, 0.7)
        SCNTransaction.commit()
    }

    private func clearDome() {
        targetNode?.removeFromParentNode()
        targetNode = nil
        for (_, n) in cellNodes { n.removeFromParentNode() }
        cellNodes.removeAll()
    }

    private static let missingColor = UIColor(red: 0.96, green: 0.62, blue: 0.10, alpha: 1)   // amber
    private static let capturedColor = UIColor(red: 0.30, green: 0.82, blue: 0.45, alpha: 1)  // green
}
