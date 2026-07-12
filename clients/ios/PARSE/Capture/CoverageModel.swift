import Foundation
import simd

/// The coverage "brain" for guided capture — pure geometry, no ARKit, so it stays deterministic and
/// testable. It models the target as a viewing **dome**: the sphere of directions you can look at it
/// from, discretized into azimuth × elevation cells. Feed it the camera position each frame; it flips
/// the cell you're currently viewing from to `captured`, and tells the HUD which cells are still
/// missing and where to send the user next.
///
/// Coordinate convention: world +Y is up (ARKit gravity-aligned). Azimuth is measured around +Y from
/// +Z (atan2(x, z)); elevation is the angle above the horizontal plane. We cover the upper hemisphere
/// plus a shallow band below the horizon, which is the useful range for orbiting a real object.
struct CoverageModel {
    /// One cell of the viewing dome.
    struct Cell: Identifiable {
        let id: Int
        let azBin: Int
        let elBin: Int
        /// Unit direction from the target toward the viewpoint this cell represents.
        let direction: SIMD3<Float>
        var captured: Bool = false
    }

    /// Number of azimuth sectors (full 360° around the object).
    let azBins: Int
    /// Elevation bands, from `minElevationDeg` up to `maxElevationDeg`.
    let elBins: Int
    let minElevationDeg: Float
    let maxElevationDeg: Float
    /// A view only counts if the camera is within this distance range of the target (metres). Views
    /// from absurdly far or from inside the object are ignored so coverage reflects usable frames.
    let minRadius: Float
    let maxRadius: Float

    /// World-space point the dome is centred on. `nil` until the user places the guide.
    private(set) var target: SIMD3<Float>?
    private(set) var cells: [Cell]

    init(azBins: Int = 16,
         elBins: Int = 3,
         minElevationDeg: Float = -10,
         maxElevationDeg: Float = 75,
         minRadius: Float = 0.2,
         maxRadius: Float = 6.0) {
        self.azBins = azBins
        self.elBins = elBins
        self.minElevationDeg = minElevationDeg
        self.maxElevationDeg = maxElevationDeg
        self.minRadius = minRadius
        self.maxRadius = maxRadius
        self.target = nil
        self.cells = CoverageModel.buildCells(azBins: azBins, elBins: elBins,
                                              minElevationDeg: minElevationDeg,
                                              maxElevationDeg: maxElevationDeg)
    }

    // MARK: - Placement & reset

    /// Anchor the dome at a world point (the object) and clear all coverage.
    mutating func place(at point: SIMD3<Float>) {
        target = point
        for i in cells.indices { cells[i].captured = false }
    }

    mutating func reset() {
        for i in cells.indices { cells[i].captured = false }
    }

    // MARK: - Per-frame ingest

    /// Record that the object was viewed from `cameraPosition`. Returns the cell index that flipped
    /// from missing → captured, or `nil` if nothing new was covered (out of range, or already had it).
    @discardableResult
    mutating func ingest(cameraPosition: SIMD3<Float>) -> Int? {
        guard let target else { return nil }
        let offset = cameraPosition - target
        let r = length(offset)
        guard r >= minRadius, r <= maxRadius, r > 1e-4 else { return nil }
        let dir = offset / r
        guard let idx = cellIndex(forDirection: dir) else { return nil }
        if cells[idx].captured { return nil }
        cells[idx].captured = true
        return idx
    }

    // MARK: - HUD queries

    var capturedCount: Int { cells.reduce(0) { $0 + ($1.captured ? 1 : 0) } }
    var totalCount: Int { cells.count }
    /// 0…1 fraction of the dome covered.
    var coverage: Double { totalCount == 0 ? 0 : Double(capturedCount) / Double(totalCount) }
    var isComplete: Bool { capturedCount == totalCount }

    /// World-space position of the nearest still-missing cell's suggested viewpoint, at `radius` from
    /// the target — i.e. where we want the user to move the camera next. `nil` if fully covered or
    /// unplaced. The view projects this to screen for the guidance arrow / glowing waypoint.
    func nextWaypoint(cameraPosition: SIMD3<Float>, radius: Float) -> SIMD3<Float>? {
        guard let target else { return nil }
        let missing = cells.filter { !$0.captured }
        guard !missing.isEmpty else { return nil }
        let camDir = normalizeOrZero(cameraPosition - target)
        // Nearest missing cell by angular distance from the current viewing direction, so the arrow
        // sends the user to the closest gap rather than across the object.
        let best = missing.min { a, b in
            simd_dot(a.direction, camDir) > simd_dot(b.direction, camDir)
        }!
        return target + best.direction * radius
    }

    // MARK: - Binning

    /// Which cell a viewing direction falls into, or `nil` if outside the covered elevation band.
    func cellIndex(forDirection dir: SIMD3<Float>) -> Int? {
        let elevation = asin(max(-1, min(1, dir.y))) * 180 / .pi
        guard elevation >= minElevationDeg, elevation <= maxElevationDeg else { return nil }
        let azBin = azimuthBin(dir)
        let elBin = elevationBin(elevation)
        // Cells are laid out elBin-major (see buildCells).
        let idx = elBin * azBins + azBin
        return (idx >= 0 && idx < cells.count) ? idx : nil
    }

    private func azimuthBin(_ dir: SIMD3<Float>) -> Int {
        var a = atan2(dir.x, dir.z)              // −π…π, around +Y from +Z
        if a < 0 { a += 2 * .pi }
        let frac = a / (2 * .pi)
        return min(azBins - 1, max(0, Int(frac * Float(azBins))))
    }

    private func elevationBin(_ elevationDeg: Float) -> Int {
        let span = maxElevationDeg - minElevationDeg
        let frac = (elevationDeg - minElevationDeg) / span
        return min(elBins - 1, max(0, Int(frac * Float(elBins))))
    }

    // MARK: - Dome construction

    private static func buildCells(azBins: Int, elBins: Int,
                                   minElevationDeg: Float, maxElevationDeg: Float) -> [Cell] {
        var out: [Cell] = []
        out.reserveCapacity(azBins * elBins)
        var id = 0
        for el in 0..<elBins {
            // Cell centre elevation = middle of its band.
            let span = maxElevationDeg - minElevationDeg
            let elCenterDeg = minElevationDeg + span * (Float(el) + 0.5) / Float(elBins)
            let elRad = elCenterDeg * .pi / 180
            for az in 0..<azBins {
                let azCenter = (Float(az) + 0.5) / Float(azBins) * 2 * .pi
                let cosE = cos(elRad)
                let dir = SIMD3<Float>(sin(azCenter) * cosE, sin(elRad), cos(azCenter) * cosE)
                out.append(Cell(id: id, azBin: az, elBin: el, direction: simd_normalize(dir)))
                id += 1
            }
        }
        return out
    }
}

private func normalizeOrZero(_ v: SIMD3<Float>) -> SIMD3<Float> {
    let n = length(v)
    return n > 1e-5 ? v / n : SIMD3<Float>(0, 0, 1)
}
