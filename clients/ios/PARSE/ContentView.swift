import SwiftUI
import PhotosUI

struct ContentView: View {
    @AppStorage("gatewayURL") private var gatewayURL = "http://192.168.1.10:8000"
    @AppStorage("prompt") private var prompt = "move the table to the other side"
    @AppStorage("object") private var object = ""

    @StateObject private var vm = CaptureViewModel()
    @State private var pickedVideo: URL?
    @State private var photoItem: PhotosPickerItem?
    @State private var showCamera = false
    @State private var showGuided = false
    @State private var showRoom = false

    private var canSubmit: Bool {
        pickedVideo != nil && !prompt.trimmingCharacters(in: .whitespaces).isEmpty && !vm.isBusy
    }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    TextField("http://<mac-ip>:8000", text: $gatewayURL)
                        .textInputAutocapitalization(.never)
                        .autocorrectionDisabled()
                        .keyboardType(.URL)
                } header: {
                    Text("Gateway")
                } footer: {
                    Text("Your Mac running parse-gateway, reachable on the same Wi-Fi.")
                }

                Section("Rearrangement") {
                    TextField("What to change", text: $prompt, axis: .vertical)
                    TextField("Object (optional, e.g. table)", text: $object)
                        .autocorrectionDisabled()
                        .textInputAutocapitalization(.never)
                }

                Section {
                    Button { showRoom = true } label: {
                        Label("Scan room (LiDAR)", systemImage: "cube.transparent")
                            .fontWeight(.semibold)
                    }
                    Button { showGuided = true } label: {
                        Label("Guided capture (object)", systemImage: "camera.viewfinder")
                    }
                    Button { showCamera = true } label: {
                        Label("Record video", systemImage: "video.fill")
                    }
                    PhotosPicker(selection: $photoItem, matching: .videos) {
                        Label("Choose from library", systemImage: "photo.on.rectangle")
                    }
                    if let v = pickedVideo {
                        Label(v.lastPathComponent, systemImage: "checkmark.circle.fill")
                            .font(.footnote).foregroundStyle(.green)
                    }
                } header: {
                    Text("Capture")
                } footer: {
                    Text("Scan room paints the LiDAR mesh as you sweep and exports camera poses + points so the server can skip COLMAP. Guided capture is for a single object.")
                }

                Section {
                    Button(action: submit) {
                        HStack {
                            if vm.isBusy { ProgressView().padding(.trailing, 4) }
                            Text(vm.isBusy ? "Processing…" : "Reconstruct & rearrange")
                        }
                    }
                    .disabled(!canSubmit)
                    if vm.isBusy {
                        Button("Cancel", role: .destructive) { vm.cancel() }
                    }
                }

                if !vm.statusText.isEmpty {
                    Section("Status") {
                        Text(vm.statusText)
                            .foregroundStyle(vm.phase == .failed ? Color.red : Color.primary)
                    }
                }

                if let img = vm.resultImage {
                    Section("Result") {
                        Image(uiImage: img)
                            .resizable().scaledToFit().cornerRadius(10)
                        if let valid = vm.physicallyValid {
                            Label(valid ? "Physically valid" : "Not physically valid",
                                  systemImage: valid ? "checkmark.seal.fill" : "exclamationmark.triangle.fill")
                                .foregroundStyle(valid ? Color.green : Color.orange)
                        }
                        ForEach(vm.scores) { s in
                            HStack {
                                Text(s.name.replacingOccurrences(of: "_", with: " ").capitalized)
                                Spacer()
                                Text(String(format: "%.2f", s.value)).monospacedDigit()
                                    .foregroundStyle(.secondary)
                            }
                        }
                    }
                }
            }
            .navigationTitle("PARSE")
            .sheet(isPresented: $showCamera) {
                CameraVideoPicker { url in pickedVideo = CaptureStore.persist(url) }
                    .ignoresSafeArea()
            }
            .fullScreenCover(isPresented: $showGuided) {
                GuidedCaptureView { url in pickedVideo = CaptureStore.persist(url) }
            }
            .fullScreenCover(isPresented: $showRoom) {
                RoomCaptureView { video, _ in
                    // The export bundle (poses + points) is saved under Documents/RoomScans for the
                    // SfM-free path; today's upload still uses the recorded video.
                    if let video { pickedVideo = CaptureStore.persist(video) }
                }
            }
            .onChange(of: photoItem) { _, item in
                guard let item else { return }
                Task {
                    if let movie = try? await item.loadTransferable(type: Movie.self) {
                        pickedVideo = CaptureStore.persist(movie.url)
                    }
                }
            }
            .task {
                // Restore the last capture so it survives an app relaunch (e.g. quitting to fix
                // connectivity, then reopening to submit).
                if pickedVideo == nil { pickedVideo = CaptureStore.latest() }
            }
        }
    }

    private func submit() {
        guard let v = pickedVideo else { return }
        vm.start(videoURL: v, prompt: prompt, object: object, baseURLString: gatewayURL)
    }
}

#Preview {
    ContentView()
}
