import SwiftUI
import UIKit

/// Drives one capture → upload → poll → result cycle against the gateway.
@MainActor
final class CaptureViewModel: ObservableObject {
    enum Phase: Equatable { case idle, uploading, processing, done, failed }

    @Published var phase: Phase = .idle
    @Published var statusText = ""
    @Published var resultImage: UIImage?
    @Published var scores: [ScoreRow] = []
    @Published var physicallyValid: Bool?

    struct ScoreRow: Identifiable { let id = UUID(); let name: String; let value: Double }

    private var task: Task<Void, Never>?

    var isBusy: Bool { phase == .uploading || phase == .processing }

    func start(videoURL: URL, prompt: String, object: String, baseURLString: String) {
        guard let client = GatewayClient(base: baseURLString) else {
            fail("Gateway URL is invalid — use http://<mac-ip>:8000"); return
        }
        resultImage = nil; scores = []; physicallyValid = nil
        task = Task {
            await run(client: client) {
                try await client.createScene(videoURL: videoURL, prompt: prompt, object: object)
            }
        }
    }

    /// ARKit/LiDAR fast path: zip the room-scan bundle (frames + poses + points) and upload it as
    /// `bundle` so the server skips COLMAP SfM.
    func startBundle(bundleDir: URL, prompt: String, object: String, baseURLString: String) {
        guard let client = GatewayClient(base: baseURLString) else {
            fail("Gateway URL is invalid — use http://<mac-ip>:8000"); return
        }
        resultImage = nil; scores = []; physicallyValid = nil
        task = Task {
            await run(client: client) {
                let zip = try BundleUpload.zip(bundleDir)
                return try await client.createScene(bundleZip: zip, prompt: prompt, object: object)
            }
        }
    }

    func cancel() {
        task?.cancel()
        phase = .idle
        statusText = ""
    }

    private func run(client: GatewayClient, upload: @escaping () async throws -> String) async {
        do {
            phase = .uploading; statusText = "Uploading capture…"
            let sceneId = try await upload()
            phase = .processing; statusText = "Queued…"

            while !Task.isCancelled {
                let s = try await client.status(sceneId: sceneId)
                statusText = Self.label(for: s.status)
                if s.status == "done" {
                    if let path = s.renderURL { resultImage = try? await client.image(atPath: path) }
                    if let arr = s.result?.arrangements.first {
                        physicallyValid = arr.physicallyValid
                        scores = arr.scores.sorted { $0.key < $1.key }
                            .map { ScoreRow(name: $0.key, value: $0.value) }
                    }
                    phase = .done
                    return
                }
                if s.status == "error" { fail(s.error ?? "Processing failed."); return }
                try await Task.sleep(nanoseconds: 2_000_000_000)
            }
        } catch is CancellationError {
            // user cancelled — leave as idle
        } catch {
            fail(error.localizedDescription)
        }
    }

    private static func label(for status: String) -> String {
        switch status {
        case "reconstructing": return "Reconstructing the scene (splats)…"
        case "rearranging":    return "Rearranging & rendering…"
        case "done":           return "Done"
        case "error":          return "Failed"
        default:               return "Queued…"
        }
    }

    private func fail(_ message: String) {
        statusText = message
        phase = .failed
    }
}
