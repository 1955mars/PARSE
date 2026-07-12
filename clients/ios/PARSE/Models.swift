import Foundation

// Mirrors the gateway's JSON. `result` is a RearrangeResult (contracts/schemas/result.schema.json),
// the same shape the web viewer consumes.

struct CreateResponse: Decodable {
    let sceneId: String
    let status: String
    enum CodingKeys: String, CodingKey { case sceneId = "scene_id"; case status }
}

struct SceneStatus: Decodable {
    let sceneId: String
    let status: String            // queued | reconstructing | rearranging | done | error
    let result: RearrangeResult?
    let renderURL: String?
    let sceneURL: String?
    let error: String?

    enum CodingKeys: String, CodingKey {
        case sceneId = "scene_id"
        case status, result, error
        case renderURL = "render_url"
        case sceneURL = "scene_url"
    }

    var isTerminal: Bool { status == "done" || status == "error" }
}

struct RearrangeResult: Decodable {
    let sceneId: String
    let arrangements: [Arrangement]
    enum CodingKeys: String, CodingKey { case sceneId = "scene_id"; case arrangements }
}

struct Arrangement: Decodable {
    let transforms: [[Double]]        // per-object 4x4 row-major
    let physicallyValid: Bool
    let scores: [String: Double]
    enum CodingKeys: String, CodingKey {
        case transforms
        case physicallyValid = "physically_valid"
        case scores
    }
}
