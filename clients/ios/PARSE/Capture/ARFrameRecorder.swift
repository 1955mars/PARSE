import AVFoundation
import CoreVideo
import Foundation

/// Records the ARKit camera stream to an H.264 `.mp4`. ARKit owns the capture device, so we can't run
/// a parallel `AVCaptureSession` — instead we pull each `ARFrame`'s `capturedImage` (a YCbCr pixel
/// buffer) and push it through an `AVAssetWriter`. The result is an ordinary video file the gateway
/// samples with ffmpeg, so nothing downstream changes.
///
/// Frames are written in the camera's native sensor orientation (landscape). Orientation doesn't
/// matter to COLMAP as long as it's consistent across frames, which it is.
final class ARFrameRecorder {
    enum RecorderError: LocalizedError {
        case alreadyRecording
        case setupFailed(String)
        var errorDescription: String? {
            switch self {
            case .alreadyRecording: return "Recorder is already running."
            case let .setupFailed(m): return "Could not start recording: \(m)"
            }
        }
    }

    private var writer: AVAssetWriter?
    private var input: AVAssetWriterInput?
    private var adaptor: AVAssetWriterInputPixelBufferAdaptor?
    private var startTime: CMTime?
    private var lastWritten: CMTime = .negativeInfinity
    /// Cap the written frame rate; ARKit delivers ~60 fps but ~30 is plenty for reconstruction and
    /// keeps the file small enough to upload over Wi-Fi.
    private let minFrameInterval = CMTime(value: 1, timescale: 30)

    private(set) var isRecording = false
    let outputURL: URL

    init() {
        outputURL = URL.temporaryDirectory
            .appending(path: "guided-capture-\(UUID().uuidString).mp4")
    }

    /// Begin a recording sized to the incoming pixel buffers.
    func start(width: Int, height: Int) throws {
        guard !isRecording else { throw RecorderError.alreadyRecording }
        try? FileManager.default.removeItem(at: outputURL)

        let writer: AVAssetWriter
        do {
            writer = try AVAssetWriter(outputURL: outputURL, fileType: .mp4)
        } catch {
            throw RecorderError.setupFailed(error.localizedDescription)
        }

        let settings: [String: Any] = [
            AVVideoCodecKey: AVVideoCodecType.h264,
            AVVideoWidthKey: width,
            AVVideoHeightKey: height,
            AVVideoCompressionPropertiesKey: [
                AVVideoAverageBitRateKey: 12_000_000,
                AVVideoMaxKeyFrameIntervalKey: 30,
            ],
        ]
        let input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        input.expectsMediaDataInRealTime = true

        let adaptor = AVAssetWriterInputPixelBufferAdaptor(
            assetWriterInput: input,
            sourcePixelBufferAttributes: [
                kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarFullRange,
                kCVPixelBufferWidthKey as String: width,
                kCVPixelBufferHeightKey as String: height,
            ])

        guard writer.canAdd(input) else {
            throw RecorderError.setupFailed("writer rejected video input")
        }
        writer.add(input)
        guard writer.startWriting() else {
            throw RecorderError.setupFailed(writer.error?.localizedDescription ?? "startWriting failed")
        }

        self.writer = writer
        self.input = input
        self.adaptor = adaptor
        self.startTime = nil
        self.lastWritten = .negativeInfinity
        self.isRecording = true
    }

    /// Append one ARKit frame. `timestamp` is `ARFrame.timestamp` (seconds). Dropped silently if the
    /// writer isn't ready or the frame rate cap hasn't elapsed.
    func append(pixelBuffer: CVPixelBuffer, timestamp: TimeInterval) {
        guard isRecording, let adaptor, let input, let writer, writer.status == .writing else { return }

        let pts = CMTime(seconds: timestamp, preferredTimescale: 1_000_000_000)
        if startTime == nil {
            startTime = pts
            writer.startSession(atSourceTime: pts)
        }
        if lastWritten != .negativeInfinity,
           CMTimeSubtract(pts, lastWritten) < minFrameInterval { return }
        guard input.isReadyForMoreMediaData else { return }
        if adaptor.append(pixelBuffer, withPresentationTime: pts) {
            lastWritten = pts
        }
    }

    /// Finish writing and return the finished file, or throw if nothing usable was recorded.
    func finish() async throws -> URL {
        guard isRecording, let writer, let input else {
            throw RecorderError.setupFailed("recorder was not running")
        }
        isRecording = false
        input.markAsFinished()
        await writer.finishWriting()
        if writer.status == .completed { return outputURL }
        throw RecorderError.setupFailed(writer.error?.localizedDescription ?? "finishWriting failed")
    }

    func cancel() {
        guard isRecording else { return }
        isRecording = false
        input?.markAsFinished()
        writer?.cancelWriting()
        try? FileManager.default.removeItem(at: outputURL)
    }
}
