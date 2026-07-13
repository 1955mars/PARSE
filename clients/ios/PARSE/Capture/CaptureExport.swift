import ARKit
import CoreImage
import Foundation
import simd

/// Writes an ARKit capture as the bundle `recon.arkit_to_colmap` consumes: a folder of frame JPEGs
/// plus `capture.json` = `{intrinsics, frames:[{name, transform}], points}`, where `transform` is the
/// 4×4 **row-major camera-to-world** in ARKit convention and `points` is a metric LiDAR point cloud
/// (x,y,z,r,g,b). This is what lets the server skip COLMAP SfM entirely (#43).
///
/// Frames are written to disk as they arrive (poses kept in memory are tiny); points are accumulated
/// and capped so a long scan doesn't blow up the JSON.
final class CaptureExport {
    let dir: URL                          // bundle root (…/RoomScans/<id>/)
    private let imagesDir: URL
    private let ci = CIContext()

    private struct FrameMeta { let name: String; let transform: [[Float]] }
    private var frames: [FrameMeta] = []
    private var intrinsics: [String: Float]?     // shared, taken from the first frame
    private var width = 0, height = 0

    private var points: [SIMD3<Float>] = []
    private var colors: [SIMD3<UInt8>] = []
    let maxPoints: Int

    init(root: URL, maxPoints: Int = 40_000) {
        self.maxPoints = maxPoints
        dir = root
        imagesDir = root.appending(path: "images")
        try? FileManager.default.createDirectory(at: imagesDir, withIntermediateDirectories: true)
    }

    var frameCount: Int { frames.count }
    var pointCount: Int { points.count }

    /// Save one keyframe: its JPEG + pose. `camera` supplies both the pose and (once) the intrinsics.
    func addFrame(pixelBuffer: CVPixelBuffer, camera: ARCamera) {
        let name = String(format: "%04d.jpg", frames.count)
        let ciImage = CIImage(cvPixelBuffer: pixelBuffer)
        if let cg = ci.createCGImage(ciImage, from: ciImage.extent),
           let data = UIImage(cgImage: cg).jpegData(compressionQuality: 0.85) {
            try? data.write(to: imagesDir.appending(path: name))
        }
        frames.append(FrameMeta(name: name, transform: Self.rowMajor(camera.transform)))

        if intrinsics == nil {
            let k = camera.intrinsics
            let res = camera.imageResolution
            width = Int(res.width); height = Int(res.height)
            intrinsics = ["fx": k.columns.0.x, "fy": k.columns.1.y,
                          "cx": k.columns.2.x, "cy": k.columns.2.y,
                          "width": Float(width), "height": Float(height)]
        }
    }

    /// Add metric world points (from unprojected LiDAR depth), reservoir-capped to `maxPoints`.
    func addPoints(_ pts: [SIMD3<Float>], _ cols: [SIMD3<UInt8>]) {
        for (i, p) in pts.enumerated() {
            if points.count < maxPoints {
                points.append(p); colors.append(i < cols.count ? cols[i] : SIMD3<UInt8>(180, 180, 180))
            } else {
                // reservoir sampling keeps a uniform subset once we're full
                let j = Int.random(in: 0..<points.count)
                if j < maxPoints { points[j] = p; colors[j] = i < cols.count ? cols[i] : colors[j] }
            }
        }
    }

    /// Write `capture.json`. Returns the bundle dir, or nil if nothing usable was captured.
    func finish() -> URL? {
        guard let intrinsics, !frames.isEmpty else { return nil }
        var obj: [String: Any] = [
            "intrinsics": intrinsics.mapValues { Double($0) },
            "frames": frames.map { ["name": $0.name, "transform": $0.transform.map { $0.map(Double.init) }] },
        ]
        obj["points"] = zip(points, colors).map { p, c in
            [Double(p.x), Double(p.y), Double(p.z), Double(c.x), Double(c.y), Double(c.z)]
        }
        guard let data = try? JSONSerialization.data(withJSONObject: obj, options: []) else { return nil }
        try? data.write(to: dir.appending(path: "capture.json"))
        return dir
    }

    /// simd column-major 4×4 → row-major [[Float]] (the JSON convention the converter expects).
    private static func rowMajor(_ m: simd_float4x4) -> [[Float]] {
        (0..<4).map { r in [m.columns.0[r], m.columns.1[r], m.columns.2[r], m.columns.3[r]] }
    }
}
