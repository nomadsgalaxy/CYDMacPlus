import ServiceManagement
import SwiftUI

/// The one and only setup screen. Shown on first launch and from the menu.
struct SetupView: View {
    @ObservedObject var settings: Settings
    @ObservedObject var device: Device
    var onDone: () -> Void

    @State private var town = Settings.shared.placeName
    @State private var townNote = ""
    @State private var openAtLogin = SMAppService.mainApp.status == .enabled
    @State private var ssid = ""
    @State private var password = ""
    @State private var wifiNote = ""
    @State private var busy = false
    @State private var pairing = false
    @State private var code = ""
    @State private var pairNote = ""

    init(settings: Settings, device: Device, onDone: @escaping () -> Void) {
        self.settings = settings
        self.device = device
        self.onDone = onDone
    }

    var body: some View {
        Form {
            Section {
                Text("Plug your Tiny Mac into this Mac with its USB cable. It shows what's playing in Music or Spotify, the time and the weather.")
                    .fixedSize(horizontal: false, vertical: true)
                Label(device.status, systemImage: device.connected ? "checkmark.circle.fill" : "cable.connector")
                    .foregroundStyle(device.connected ? Color.green : Color.secondary)
            }

            Section("Weather") {
                TextField("Your town", text: $town, prompt: Text("e.g. Philadelphia"))
                if !townNote.isEmpty { Text(townNote).font(.caption).foregroundStyle(.secondary) }
                Picker("Temperature", selection: $settings.celsius) {
                    Text("°F").tag(false)
                    Text("°C").tag(true)
                }
                .pickerStyle(.segmented)
            }

            Section("Dim the screen at night") {
                Picker("From", selection: $settings.nightFrom) {
                    ForEach(0..<24, id: \.self) { Text(hourLabel($0)).tag($0) }
                }
                Picker("Until", selection: $settings.nightTo) {
                    ForEach(0..<24, id: \.self) { Text(hourLabel($0)).tag($0) }
                }
            }

            Section {
                Toggle("Open Tiny Mac when I log in", isOn: $openAtLogin)
                    .onChange(of: openAtLogin) { _, on in
                        do {
                            if on { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }
                        } catch {
                            NSLog("[TinyMac] login item: %@", error.localizedDescription)
                        }
                    }
            }

            Section {
                DisclosureGroup("Use Wi-Fi instead of the cable (optional)") {
                    Text("Keep the cable plugged in for this step. After that the Tiny Mac only needs power.")
                        .font(.caption).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    TextField("Wi-Fi name", text: $ssid)
                    SecureField("Wi-Fi password", text: $password)
                    Button("Send to Tiny Mac") {
                        if device.sendWifi(ssid: ssid, password: password) {
                            wifiNote = "Sent. It'll join \(ssid) in a few seconds. Unplug it whenever you like."
                        } else {
                            wifiNote = "Connect it with the cable first."
                        }
                    }
                    .disabled(ssid.isEmpty)
                    if !wifiNote.isEmpty { Text(wifiNote).font(.caption) }
                }
            }

            if device.unpaired != nil {
                Section("Pair over Wi-Fi") {
                    if !pairing {
                        Text("There's a Tiny Mac on your network that this Mac hasn't paired with yet.")
                            .fixedSize(horizontal: false, vertical: true)
                        Button("Pair") {
                            pairNote = ""
                            device.startPairing { err in
                                pairing = err == nil
                                pairNote = err ?? ""
                            }
                        }
                    } else {
                        Text("Type the 6-digit code that's on the Tiny Mac's screen.")
                        TextField("Code", text: $code)
                        Button("Pair") {
                            device.finishPairing(code: code) { err in
                                pairNote = err ?? "Paired."
                                if err == nil { pairing = false; code = "" }
                            }
                        }
                        .disabled(code.filter(\.isNumber).count != 6)
                    }
                    if !pairNote.isEmpty { Text(pairNote).font(.caption) }
                }
            }

            HStack {
                Spacer()
                Button(busy ? "Looking up \(town)…" : "Done") { finish() }
                    .keyboardShortcut(.defaultAction)
                    .disabled(busy)
            }
        }
        .formStyle(.grouped)
        .frame(width: 440)
        .padding(.bottom, 8)
    }

    private func hourLabel(_ h: Int) -> String {
        h == 0 ? "Midnight" : h == 12 ? "Noon" : h < 12 ? "\(h) AM" : "\(h - 12) PM"
    }

    private func finish() {
        let wanted = town.trimmingCharacters(in: .whitespaces)
        guard wanted != settings.placeName, !wanted.isEmpty else {
            settings.setupDone = true
            onDone()
            return
        }
        busy = true
        Task { @MainActor in
            let place = await Weather.lookUp(wanted)
            busy = false
            guard let place else {
                townNote = "Couldn't find \"\(wanted)\". Try the nearest bigger town."
                return
            }
            settings.placeName = place.name
            settings.latitude = place.latitude
            settings.longitude = place.longitude
            town = place.name
            townNote = ""
            settings.setupDone = true
            onDone()
        }
    }
}
