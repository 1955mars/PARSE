import Foundation
import simd

/// Coverage guidance for a **room** scan — pure geometry, no ARKit, so it stays deterministic and
/// testable. Unlike the object dome (you orbit *around* a subject), here you stand *inside* the space
/// and sweep the camera outward, so we bin the **viewing direction** (azimuth around the room × a few
/// pitch bands) and mark a cell covered once you've pointed there. It reports coverage and the nearest
/// gap so the HUD can steer you to the walls/corners you haven't swept.
///
/// The painted LiDAR mesh is the *visual* proof of coverage; this model supplies the coverage % and
/// the "scan this way" arrow — a simple, robust proxy that doesn't need to know the room's extent.
struct RoomCoverageModel {
    struct Cell: Identifiable {
        let id: Int
        let azBin: Int
        let pitchBin: Int
        /// Unit viewing direction at this cell's centre (world frame, +Y up).
        let direction: SIMD3<Float>
        var covered: Bool = false
    }

    let azBins: Int
    let pitchBins: Int
    let minPitchDeg: Float
    let maxPitchDeg: Float
    private(set) var cells: [Cell]

    init(azBins: Int = 24, pitchBins: Int = 3, minPitchDeg: Float = -35, maxPitchDeg: Float = 45) {
        self.azBins = azBins
        self.pitchBins = pitchBins
        self.minPitchDeg = minPitchDeg
        self.maxPitchDeg = maxPitchDeg
        self.cells = RoomCoverageModel.buildCells(azBins: azBins, pitchBins: pitchBins,
                                                  minPitchDeg: minPitchDeg, maxPitchDeg: maxPitchDeg)
    }

    mutating func reset() {
        for i in cells.indices { cells[i].covered = false }
    }

    /// Mark the cell the camera is currently looking along as covered. `forward` is the camera's view
    /// direction in world space (ARKit: -Z of the camera transform). Returns the flipped cell, if any.
    @discardableResult
    mutating func ingest(forward: SIMD3<Float>) -> Int? {
        let len = length(forward)
        guard len > 1e-4 else { return nil }
        guard let idx = cellIndex(forDirection: forward / len) else { return nil }
        if cells[idx].covered { return nil }
        cells[idx].covered = true
        return idx
    }

    var coveredCount: Int { cells.reduce(0) { $0 + ($1.covered ? 1 : 0) } }
    var totalCount: Int { cells.count }
    var coverage: Double { totalCount == 0 ? 0 : Double(coveredCount) / Double(totalCount) }
    var isComplete: Bool { coveredCount == totalCount }

    /// World-space direction of the nearest uncovered cell relative to where the camera currently
    /// looks — i.e. which way to turn/sweep next. `nil` when complete.
    func nearestGapDirection(forward: SIMD3<Float>) -> SIMD3<Float>? {
        let uncovered = cells.filter { !$0.covered }
        guard !uncovered.isEmpty else { return nil }
        let f = normalizeOrForward(forward)
        let best = uncovered.max { simd_dot($0.direction, f) < simd_dot($1.direction, f) }!
        return best.direction
    }

    func cellIndex(forDirection dir: SIMD3<Float>) -> Int? {
        let pitch = asin(max(-1, min(1, dir.y))) * 180 / .pi
        let clamped = max(minPitchDeg, min(maxPitchDeg, pitch))
        var az = atan2(dir.x, dir.z)          // around +Y from +Z
        if az < 0 { az += 2 * .pi }
        let azBin = min(azBins - 1, max(0, Int(az / (2 * .pi) * Float(azBins))))
        let span = maxPitchDeg - minPitchDeg
        let pitchBin = min(pitchBins - 1, max(0, Int((clamped - minPitchDeg) / span * Float(pitchBins))))
        let idx = pitchBin * azBins + azBin
        return (idx >= 0 && idx < cells.count) ? idx : nil
    }

    private static func buildCells(azBins: Int, pitchBins: Int,
                                   minPitchDeg: Float, maxPitchDeg: Float) -> [Cell] {
        var out: [Cell] = []
        var id = 0
        let span = maxPitchDeg - minPitchDeg
        for p in 0..<pitchBins {
            let pitchDeg = minPitchDeg + span * (Float(p) + 0.5) / Float(pitchBins)
            let pr = pitchDeg * .pi / 180
            for a in 0..<azBins {
                let az = (Float(a) + 0.5) / Float(azBins) * 2 * .pi
                let cp = cos(pr)
                let dir = simd_normalize(SIMD3<Float>(sin(az) * cp, sin(pr), cos(az) * cp))
                out.append(Cell(id: id, azBin: a, pitchBin: p, direction: dir))
                id += 1
            }
        }
        return out
    }
}

private func normalizeOrForward(_ v: SIMD3<Float>) -> SIMD3<Float> {
    let n = length(v)
    return n > 1e-5 ? v / n : SIMD3<Float>(0, 0, -1)
}
