# clients/ios — PARSE capture app

The **iOS lane** of M1-6. A minimal SwiftUI app: record (or pick) a short video of a space, send it
to the gateway running on your Mac, and view the rearranged result.

```
iPhone: capture video ──▶ POST /v1/scenes ──▶ poll ──▶ view render + scores
                          (Mac on the same Wi-Fi, running parse-gateway)
```

**Why the Mac does the work.** Full 3DGS reconstruction (COLMAP + msplat) and the C++ engine can't
run on an iPhone at this stage, so the phone captures + displays and the laptop reconstructs +
rearranges. No cloud/server setup — the gateway is just `parse-gateway` on localhost/LAN. (On-device
ARKit poses/LiDAR could later offload SfM to the phone; see the gateway README.)

## Build & run

Requires Xcode (built against iOS 26.2 SDK). The project is generated from `project.yml` with
[XcodeGen](https://github.com/yonaskolb/XcodeGen); `PARSE.xcodeproj` is committed, so you can just open it.

```bash
open clients/ios/PARSE.xcodeproj        # or, after editing project.yml:  (cd clients/ios && xcodegen)
```

Build for the simulator from the CLI:

```bash
cd clients/ios
xcodebuild -project PARSE.xcodeproj -scheme PARSE \
  -sdk iphonesimulator -destination 'platform=iOS Simulator,name=iPhone 17' \
  CODE_SIGNING_ALLOWED=NO build
```

Recording a video needs a real device (the Simulator has no camera — use **Choose from library** there).
**Guided capture** additionally needs ARKit, so it's device-only; it falls back to a message in the Simulator.

## Guided capture

The best captures for 3DGS need dense, all-around coverage. **Guided capture** (`camera.viewfinder`)
uses ARKit's real-time 6DoF pose to steer the user there: tap to place a guide on the object, then a
**coverage dome** of cells appears around it — amber = still-missing viewpoints, green = captured. As
you orbit, cells you view from flip green; a **guidance arrow** points to the nearest gap, a **coverage
ring** tracks 0→100%, and nudges warn on excessive motion or degraded tracking. On **Done** the ARKit
frame stream (recorded to `.mp4` via `AVAssetWriter`, since ARKit owns the camera) feeds the same
upload path — the backend is unchanged.

![guided capture HUD](https://raw.githubusercontent.com/1955mars/PARSE/feat/guided-capture/docs/img/guided-capture/hud.jpg)

Coverage is modelled as azimuth × elevation cells of a viewing dome (`CoverageModel`, pure `simd` so
it's deterministic and testable). The first release targets **orbit-style** capture of an object;
the model is structured so a room-scale "walk the perimeter" mode can extend it.

## Use

1. Start the gateway on your Mac (see `gateway/README.md`) and note its LAN address.
2. In the app, set **Gateway** to `http://<mac-ip>:8000`, enter a **prompt** (e.g. "move the table to
   the other side"), optionally name the **object**.
3. **Record video** (device) or **Choose from library**, then **Reconstruct & rearrange**.
4. The app polls and shows the rearranged render, the `physically_valid` badge, and the scores from
   the `RearrangeResult` (`contracts/schemas/result.schema.json`).

## Structure

| File | |
|---|---|
| `PARSEApp.swift` | app entry |
| `ContentView.swift` | the single screen (gateway URL, prompt, capture, result) |
| `CaptureViewModel.swift` | upload → poll → result state machine |
| `GatewayClient.swift` | async URLSession client (multipart upload, status, image) — no deps |
| `Models.swift` | `Codable` mirrors of the gateway JSON |
| `VideoPicker.swift` | camera recorder + library-video import |
| `Capture/CoverageModel.swift` | viewing-dome coverage logic (pure `simd`, deterministic) |
| `Capture/GuidedCaptureController.swift` | `ARSession` delegate → coverage + recording + HUD state |
| `Capture/ARFrameRecorder.swift` | `ARFrame` pixel buffers → H.264 `.mp4` via `AVAssetWriter` |
| `Capture/GuidedCaptureView.swift` | AR view + SwiftUI HUD (dome, arrow, coverage ring) |
| `Info.plist` | camera/mic/photo usage + `NSAllowsLocalNetworking` (the gateway is plain http on LAN) |

## Notes

- `NSAllowsLocalNetworking` permits cleartext http to the LAN gateway without disabling ATS globally.
- In-app the gateway URL persists via `@AppStorage`.
