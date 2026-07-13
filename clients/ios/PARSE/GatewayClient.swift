import Foundation
import UIKit

enum GatewayError: LocalizedError {
    case badBaseURL
    case http(Int, String)
    case decoding(String)

    var errorDescription: String? {
        switch self {
        case .badBaseURL: return "Gateway URL is invalid."
        case let .http(code, body): return "Server error \(code): \(body)"
        case let .decoding(what): return "Unexpected response: \(what)"
        }
    }
}

/// Thin async client for the PARSE gateway. Uploads a captured video, polls for the result, and
/// fetches the rearranged render. No third-party deps — URLSession only.
struct GatewayClient {
    let baseURL: URL

    init?(base: String) {
        guard let url = URL(string: base.trimmingCharacters(in: .whitespaces)),
              url.scheme != nil, url.host != nil else { return nil }
        self.baseURL = url
    }

    /// POST /v1/scenes (multipart, `video`) → scene_id — the COLMAP path.
    func createScene(videoURL: URL, prompt: String, object: String) async throws -> String {
        try await postScene(fileField: "video", fileURL: videoURL, contentType: "video/mp4",
                            prompt: prompt, object: object)
    }

    /// POST /v1/scenes (multipart, `bundle` zip) → scene_id — the ARKit/LiDAR fast path (no SfM).
    func createScene(bundleZip: URL, prompt: String, object: String) async throws -> String {
        try await postScene(fileField: "bundle", fileURL: bundleZip, contentType: "application/zip",
                            prompt: prompt, object: object)
    }

    private func postScene(fileField: String, fileURL: URL, contentType: String,
                           prompt: String, object: String) async throws -> String {
        var req = URLRequest(url: baseURL.appendingPathComponent("v1/scenes"))
        req.httpMethod = "POST"
        let boundary = "parse-\(UUID().uuidString)"
        req.setValue("multipart/form-data; boundary=\(boundary)", forHTTPHeaderField: "Content-Type")

        let body = try multipartBody(boundary: boundary, fileField: fileField, fileURL: fileURL,
                                     contentType: contentType, prompt: prompt, object: object)
        let (data, resp) = try await URLSession.shared.upload(for: req, from: body)
        try Self.check(resp, data)
        do {
            return try JSONDecoder().decode(CreateResponse.self, from: data).sceneId
        } catch { throw GatewayError.decoding("POST /v1/scenes") }
    }

    /// GET /v1/scenes/{id}
    func status(sceneId: String) async throws -> SceneStatus {
        let url = baseURL.appendingPathComponent("v1/scenes/\(sceneId)")
        let (data, resp) = try await URLSession.shared.data(from: url)
        try Self.check(resp, data)
        do {
            return try JSONDecoder().decode(SceneStatus.self, from: data)
        } catch { throw GatewayError.decoding("GET /v1/scenes/{id}") }
    }

    /// Fetch a render/image by the server-supplied relative path (e.g. "/v1/scenes/{id}/render.png").
    func image(atPath path: String) async throws -> UIImage? {
        guard let url = URL(string: path, relativeTo: baseURL) else { throw GatewayError.badBaseURL }
        let (data, resp) = try await URLSession.shared.data(from: url)
        try Self.check(resp, data)
        return UIImage(data: data)
    }

    // MARK: - helpers

    private func multipartBody(boundary: String, fileField: String, fileURL: URL,
                               contentType: String, prompt: String, object: String) throws -> Data {
        var body = Data()
        func field(_ name: String, _ value: String) {
            body.append("--\(boundary)\r\n")
            body.append("Content-Disposition: form-data; name=\"\(name)\"\r\n\r\n")
            body.append("\(value)\r\n")
        }
        let fileData = try Data(contentsOf: fileURL)
        body.append("--\(boundary)\r\n")
        body.append("Content-Disposition: form-data; name=\"\(fileField)\"; filename=\"\(fileURL.lastPathComponent)\"\r\n")
        body.append("Content-Type: \(contentType)\r\n\r\n")
        body.append(fileData)
        body.append("\r\n")
        field("prompt", prompt)
        field("object", object)
        body.append("--\(boundary)--\r\n")
        return body
    }

    private static func check(_ resp: URLResponse, _ data: Data) throws {
        guard let http = resp as? HTTPURLResponse else { return }
        guard (200..<300).contains(http.statusCode) else {
            let body = String(data: data, encoding: .utf8) ?? ""
            throw GatewayError.http(http.statusCode, String(body.prefix(300)))
        }
    }
}

private extension Data {
    mutating func append(_ string: String) { append(Data(string.utf8)) }
}
