import Foundation

/// Persists captures so they survive an app relaunch. Guided, camera, and library captures all arrive
/// as files in the (purgeable) temporary directory and are referenced only in memory, so killing the
/// app loses them — you'd capture, quit to fix something, reopen, and the video would be gone.
///
/// `CaptureStore` copies a finished capture into `Documents/Captures` (which is backed up and not
/// purged) and hands back the most recent one on launch. It keeps only the last few to bound disk use.
enum CaptureStore {
    private static let dirName = "Captures"

    static var directory: URL {
        let base = URL.documentsDirectory.appending(path: dirName)
        try? FileManager.default.createDirectory(at: base, withIntermediateDirectories: true)
        return base
    }

    /// Copy `src` into the captures directory, prune to the most recent `keep`, and return the stored
    /// URL. Best-effort: on any copy failure returns the original URL so the flow still works.
    @discardableResult
    static func persist(_ src: URL, keep: Int = 5) -> URL {
        let ext = src.pathExtension.isEmpty ? "mp4" : src.pathExtension
        let stamp = Int(Date().timeIntervalSince1970)
        let dest = directory.appending(path: "capture-\(stamp)-\(UUID().uuidString.prefix(8)).\(ext)")
        do {
            try FileManager.default.copyItem(at: src, to: dest)
        } catch {
            return src
        }
        prune(keep: keep)
        return dest
    }

    /// The most recently saved capture, if any — used to restore state on launch.
    static func latest() -> URL? { contents().first }

    /// Captures, newest first.
    private static func contents() -> [URL] {
        let fm = FileManager.default
        let items = (try? fm.contentsOfDirectory(at: directory,
                                                 includingPropertiesForKeys: [.contentModificationDateKey])) ?? []
        return items.sorted { a, b in
            let da = (try? a.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            let db = (try? b.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            return da > db
        }
    }

    private static func prune(keep: Int) {
        let all = contents()
        guard all.count > keep else { return }
        for url in all[keep...] { try? FileManager.default.removeItem(at: url) }
    }
}
