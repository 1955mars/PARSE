import Foundation

/// Zips a room-scan bundle directory (`images/` + `capture.json`) into a single `.zip` for upload.
/// Uses `NSFileCoordinator`'s `.forUploading` intent, which produces a zip of the folder with no
/// third-party dependency. The gateway finds `capture.json` recursively, so the enclosing folder in
/// the archive is fine.
enum BundleUpload {
    enum ZipError: LocalizedError {
        case failed(String)
        var errorDescription: String? {
            switch self { case let .failed(m): return "Could not package the scan: \(m)" }
        }
    }

    static func zip(_ dir: URL) throws -> URL {
        var coordError: NSError?
        var out: URL?
        var copyError: Error?
        NSFileCoordinator().coordinate(readingItemAt: dir, options: [.forUploading],
                                       error: &coordError) { zipURL in
            // The coordinated zip is a temp file valid only inside this block — copy it out.
            let dest = URL.temporaryDirectory.appending(path: dir.lastPathComponent + ".zip")
            try? FileManager.default.removeItem(at: dest)
            do {
                try FileManager.default.copyItem(at: zipURL, to: dest)
                out = dest
            } catch { copyError = error }
        }
        if let coordError { throw ZipError.failed(coordError.localizedDescription) }
        if let copyError { throw ZipError.failed(copyError.localizedDescription) }
        guard let out else { throw ZipError.failed("no archive produced") }
        return out
    }
}
