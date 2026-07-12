import ARKit
import SceneKit
import SwiftUI

/// Full-screen guided capture: a live AR view with a coverage dome and on-screen cues that steer the
/// user to orbit the object until every angle is covered, then hands the recorded `.mp4` back.
struct GuidedCaptureView: View {
    /// Called with the finished video when the user taps Done.
    var onFinished: (URL) -> Void

    @Environment(\.dismiss) private var dismiss
    @StateObject private var controller = GuidedCaptureController()
    @State private var finishing = false

    var body: some View {
        Group {
            if ARWorldTrackingConfiguration.isSupported {
                captureScreen
            } else {
                unsupported
            }
        }
        .statusBarHidden()
    }

    // MARK: - Main screen

    private var captureScreen: some View {
        ZStack {
            ARContainer(controller: controller)
                .ignoresSafeArea()

            GuidanceArrow(point: controller.waypointScreen,
                          onScreen: controller.waypointOnScreen,
                          active: controller.placed && !controller.isComplete)
                .allowsHitTesting(false)

            VStack {
                topBar
                Spacer()
                messageBar
                controls
            }
            .padding()
        }
        .onDisappear { controller.cancel() }
    }

    private var topBar: some View {
        HStack(alignment: .top) {
            Button { controller.cancel(); dismiss() } label: {
                Image(systemName: "xmark")
                    .font(.headline).padding(10)
                    .background(.ultraThinMaterial, in: Circle())
            }
            Spacer()
            if controller.placed {
                CoverageRing(fraction: controller.coverage,
                             captured: controller.capturedCount,
                             total: controller.totalCount)
            }
        }
        .foregroundStyle(.white)
    }

    private var messageBar: some View {
        VStack(spacing: 8) {
            if let nudge = controller.motionNudge {
                Label(nudge, systemImage: "hand.raised.fill")
                    .font(.subheadline.weight(.semibold))
                    .padding(.horizontal, 14).padding(.vertical, 8)
                    .background(.orange.opacity(0.9), in: Capsule())
                    .foregroundStyle(.white)
            }
            Text(controller.trackingMessage)
                .font(.callout.weight(.medium))
                .multilineTextAlignment(.center)
                .padding(.horizontal, 16).padding(.vertical, 10)
                .background(.ultraThinMaterial, in: RoundedRectangle(cornerRadius: 14))
                .foregroundStyle(.white)
        }
        .padding(.bottom, 8)
    }

    @ViewBuilder private var controls: some View {
        if !controller.placed {
            // Placement stage — the AR view's tap gesture drops the guide, which starts recording.
            Color.clear.frame(height: 0)
        } else {
            VStack(spacing: 10) {
                if controller.isRecording {
                    // Recording started automatically on placement, so the whole orbit is captured.
                    Label("REC", systemImage: "record.circle.fill")
                        .font(.subheadline.weight(.bold))
                        .padding(.horizontal, 12).padding(.vertical, 6)
                        .background(.red.opacity(0.9), in: Capsule())
                        .foregroundStyle(.white)
                        .symbolEffect(.pulse, options: .repeating)
                }
                Button(action: finish) {
                    HStack {
                        if finishing { ProgressView().tint(.white).padding(.trailing, 4) }
                        Label(controller.isComplete ? "Done — coverage complete" : "Done (finish early)",
                              systemImage: "checkmark.circle.fill")
                    }
                    .font(.headline).frame(maxWidth: .infinity)
                    .padding(.vertical, 14)
                    .background(controller.isComplete ? Color.green : Color.blue,
                                in: RoundedRectangle(cornerRadius: 16))
                    .foregroundStyle(.white)
                }
                .disabled(finishing)
            }
        }
    }

    private func finish() {
        finishing = true
        controller.stopRecording { result in
            finishing = false
            switch result {
            case let .success(url):
                onFinished(url)
                dismiss()
            case .failure:
                dismiss()
            }
        }
    }

    // MARK: - Simulator / unsupported fallback

    private var unsupported: some View {
        VStack(spacing: 16) {
            Image(systemName: "arkit").font(.system(size: 44))
            Text("Guided capture needs a device with ARKit.")
                .multilineTextAlignment(.center)
            Text("Run on an iPhone/iPad, or use “Choose from library” in the Simulator.")
                .font(.footnote).foregroundStyle(.secondary)
                .multilineTextAlignment(.center)
            Button("Close") { dismiss() }.buttonStyle(.borderedProminent)
        }
        .padding()
    }
}

// MARK: - AR view container

/// Wraps `ARSCNView` and forwards taps to the controller for guide placement.
private struct ARContainer: UIViewRepresentable {
    let controller: GuidedCaptureController

    func makeUIView(context: Context) -> ARSCNView {
        let view = ARSCNView(frame: .zero)
        view.automaticallyUpdatesLighting = true
        let tap = UITapGestureRecognizer(target: context.coordinator,
                                         action: #selector(Coordinator.handleTap(_:)))
        view.addGestureRecognizer(tap)
        context.coordinator.view = view
        controller.attach(to: view)
        return view
    }

    func updateUIView(_ uiView: ARSCNView, context: Context) {}

    func makeCoordinator() -> Coordinator { Coordinator(controller: controller) }

    final class Coordinator: NSObject {
        let controller: GuidedCaptureController
        weak var view: ARSCNView?
        init(controller: GuidedCaptureController) { self.controller = controller }

        @objc func handleTap(_ g: UITapGestureRecognizer) {
            guard let view else { return }
            controller.placeGuide(atViewPoint: g.location(in: view))
        }
    }
}

// MARK: - HUD pieces

/// Circular coverage progress with a captured/total readout.
private struct CoverageRing: View {
    let fraction: Double
    let captured: Int
    let total: Int

    var body: some View {
        ZStack {
            Circle().stroke(.white.opacity(0.25), lineWidth: 6)
            Circle()
                .trim(from: 0, to: max(0.001, fraction))
                .stroke(fraction >= 1 ? Color.green : Color.orange,
                        style: StrokeStyle(lineWidth: 6, lineCap: .round))
                .rotationEffect(.degrees(-90))
                .animation(.easeOut(duration: 0.25), value: fraction)
            VStack(spacing: 0) {
                Text("\(Int(fraction * 100))%").font(.headline.monospacedDigit())
                Text("\(captured)/\(total)").font(.caption2.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
        }
        .frame(width: 66, height: 66)
        .padding(8)
        .background(.ultraThinMaterial, in: Circle())
    }
}

/// Points the user toward the next missing viewpoint: a pulsing ring when it's on screen, or an edge
/// chevron rotated toward it when it's behind/off screen.
private struct GuidanceArrow: View {
    let point: CGPoint?
    let onScreen: Bool
    let active: Bool

    @State private var pulse = false

    var body: some View {
        GeometryReader { geo in
            if active, let p = point {
                if onScreen && geo.frame(in: .local).contains(p) {
                    Circle()
                        .stroke(Color.orange, lineWidth: 3)
                        .frame(width: pulse ? 74 : 54, height: pulse ? 74 : 54)
                        .opacity(pulse ? 0.3 : 0.9)
                        .position(p)
                } else {
                    let center = CGPoint(x: geo.size.width / 2, y: geo.size.height / 2)
                    let angle = atan2(p.y - center.y, p.x - center.x)
                    Image(systemName: "arrow.up")
                        .font(.system(size: 46, weight: .bold))
                        .foregroundStyle(.orange)
                        .rotationEffect(.radians(angle + .pi / 2))
                        .position(edgePoint(center: center, angle: angle, size: geo.size))
                        .shadow(radius: 4)
                }
            }
        }
        .onAppear {
            withAnimation(.easeInOut(duration: 0.7).repeatForever(autoreverses: true)) { pulse = true }
        }
    }

    /// A point near the screen edge in the direction of `angle`, so the chevron sits where the user
    /// should turn toward.
    private func edgePoint(center: CGPoint, angle: CGFloat, size: CGSize) -> CGPoint {
        let radius = min(size.width, size.height) * 0.36
        return CGPoint(x: center.x + cos(angle) * radius, y: center.y + sin(angle) * radius)
    }
}
