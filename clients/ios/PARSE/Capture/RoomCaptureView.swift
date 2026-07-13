import ARKit
import SceneKit
import SwiftUI

/// Full-screen LiDAR **room** capture: the ARKit scene mesh paints in over real surfaces as you sweep,
/// a coverage ring and gap arrow steer you to unscanned walls/corners, and on Done it hands back a
/// recorded video plus an export bundle (frames + poses + LiDAR points) for SfM-free reconstruction.
struct RoomCaptureView: View {
    /// Called with the recorded video and (if produced) the ARKit export bundle directory.
    var onFinished: (_ video: URL?, _ bundle: URL?) -> Void

    @Environment(\.dismiss) private var dismiss
    @StateObject private var controller = RoomCaptureController()
    @State private var finishing = false

    var body: some View {
        Group {
            if ARWorldTrackingConfiguration.isSupported {
                scanScreen
            } else {
                unsupported
            }
        }
        .statusBarHidden()
    }

    private var scanScreen: some View {
        ZStack {
            RoomARContainer(controller: controller).ignoresSafeArea()

            RoomGapArrow(point: controller.gapScreen, onScreen: controller.gapOnScreen,
                         active: !controller.isComplete)
                .allowsHitTesting(false)

            VStack {
                topBar
                Spacer()
                messageBar
                doneButton
            }
            .padding()
        }
        .onDisappear { controller.cancel() }
    }

    private var topBar: some View {
        HStack(alignment: .top) {
            Button { controller.cancel(); dismiss() } label: {
                Image(systemName: "xmark").font(.headline).padding(10)
                    .background(.ultraThinMaterial, in: Circle())
            }
            Spacer()
            RoomCoverageRing(fraction: controller.coverage, frames: controller.frameCount)
        }
        .foregroundStyle(.white)
    }

    private var messageBar: some View {
        VStack(spacing: 8) {
            if !controller.hasLiDAR {
                Label("No LiDAR — capturing poses only", systemImage: "exclamationmark.triangle.fill")
                    .font(.footnote.weight(.semibold))
                    .padding(.horizontal, 12).padding(.vertical, 6)
                    .background(.orange.opacity(0.9), in: Capsule()).foregroundStyle(.white)
            }
            if let nudge = controller.motionNudge {
                Label(nudge, systemImage: "hand.raised.fill")
                    .font(.subheadline.weight(.semibold))
                    .padding(.horizontal, 14).padding(.vertical, 8)
                    .background(.orange.opacity(0.9), in: Capsule()).foregroundStyle(.white)
            }
            Text(controller.isComplete ? "Coverage complete — tap Done." : controller.trackingMessage)
                .font(.callout.weight(.medium)).multilineTextAlignment(.center)
                .padding(.horizontal, 16).padding(.vertical, 10)
                .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 14))
                .foregroundStyle(.white)
        }
        .padding(.bottom, 8)
    }

    private var doneButton: some View {
        VStack(spacing: 10) {
            if controller.isRecording {
                Label("Scanning", systemImage: "record.circle.fill")
                    .font(.subheadline.weight(.bold))
                    .padding(.horizontal, 12).padding(.vertical, 6)
                    .background(.red.opacity(0.9), in: Capsule()).foregroundStyle(.white)
                    .symbolEffect(.pulse, options: .repeating)
            }
            Button(action: finish) {
                HStack {
                    if finishing { ProgressView().tint(.white).padding(.trailing, 4) }
                    Label(controller.isComplete ? "Done — coverage complete" : "Done",
                          systemImage: "checkmark.circle.fill")
                }
                .font(.headline).frame(maxWidth: .infinity).padding(.vertical, 14)
                .background(controller.isComplete ? Color.green : Color.blue,
                            in: RoundedRectangle(cornerRadius: 16))
                .foregroundStyle(.white)
            }
            .disabled(finishing)
        }
    }

    private func finish() {
        finishing = true
        controller.finish { video, bundle in
            finishing = false
            onFinished(video, bundle)
            dismiss()
        }
    }

    private var unsupported: some View {
        VStack(spacing: 16) {
            Image(systemName: "arkit").font(.system(size: 44))
            Text("Room capture needs a device with ARKit (LiDAR recommended).")
                .multilineTextAlignment(.center)
            Button("Close") { dismiss() }.buttonStyle(.borderedProminent)
        }
        .padding()
    }
}

// MARK: - AR container

private struct RoomARContainer: UIViewRepresentable {
    let controller: RoomCaptureController

    func makeUIView(context: Context) -> ARSCNView {
        let view = ARSCNView(frame: .zero)
        view.automaticallyUpdatesLighting = true
        controller.attach(to: view)
        return view
    }

    func updateUIView(_ uiView: ARSCNView, context: Context) {}
}

// MARK: - HUD pieces

private struct RoomCoverageRing: View {
    let fraction: Double
    let frames: Int

    var body: some View {
        ZStack {
            Circle().stroke(.white.opacity(0.25), lineWidth: 6)
            Circle().trim(from: 0, to: max(0.001, fraction))
                .stroke(fraction >= 1 ? Color.green : Color.orange,
                        style: StrokeStyle(lineWidth: 6, lineCap: .round))
                .rotationEffect(.degrees(-90))
                .animation(.easeOut(duration: 0.25), value: fraction)
            VStack(spacing: 0) {
                Text("\(Int(fraction * 100))%").font(.headline.monospacedDigit())
                Text("scanned").font(.caption2).foregroundStyle(.secondary)
            }
        }
        .frame(width: 66, height: 66).padding(8)
        .background(.ultraThinMaterial, in: Circle())
    }
}

private struct RoomGapArrow: View {
    let point: CGPoint?
    let onScreen: Bool
    let active: Bool
    @State private var pulse = false

    var body: some View {
        GeometryReader { geo in
            if active, let p = point {
                if onScreen && geo.frame(in: .local).contains(p) {
                    Circle().stroke(Color.orange, lineWidth: 3)
                        .frame(width: pulse ? 74 : 54, height: pulse ? 74 : 54)
                        .opacity(pulse ? 0.3 : 0.9).position(p)
                } else {
                    let c = CGPoint(x: geo.size.width / 2, y: geo.size.height / 2)
                    let a = atan2(p.y - c.y, p.x - c.x)
                    let r = min(geo.size.width, geo.size.height) * 0.36
                    Image(systemName: "arrow.up").font(.system(size: 46, weight: .bold))
                        .foregroundStyle(.orange).rotationEffect(.radians(a + .pi / 2))
                        .position(x: c.x + cos(a) * r, y: c.y + sin(a) * r).shadow(radius: 4)
                }
            }
        }
        .onAppear {
            withAnimation(.easeInOut(duration: 0.7).repeatForever(autoreverses: true)) { pulse = true }
        }
    }
}
