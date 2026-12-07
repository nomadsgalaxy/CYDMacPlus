import AppKit
import SwiftUI

final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let settings = Settings.shared
    private let device = Device()
    private let player = NowPlaying()
    private let brightness = Brightness()
    private var sentBrightness: [String: Any] = [:]
    private var statusItem: NSStatusItem!
    private var setupWindow: NSWindow?
    private var timers: [Timer] = []

    private var track: Track?
    private var artTrackID = ""       // track the current art belongs to
    private var artJPEG: Data?
    private var artID = ""
    private var weatherFrame: [String: Any]?

    func applicationDidFinishLaunching(_ notification: Notification) {
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        statusItem.button?.image = NSImage(systemSymbolName: "desktopcomputer", accessibilityDescription: "Tiny Mac")
        let menu = NSMenu()
        menu.delegate = self
        statusItem.menu = menu

        device.onConnect = { [weak self] in self?.sendEverything() }
        device.onCommand = { [weak self] cmd in
            self?.player.command(cmd)
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) { self?.poll() }
        }
        device.onNeedArt = { [weak self] id, off in
            guard let self, id == self.artID else { return }  // art we've moved on from: ignore
            self.sendArt(from: off)
        }
        brightness.onChange = { [weak self] in self?.sendBrightness() }

        timers = [
            Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in self?.poll() },
            Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in self?.device.tick() },
            // Twice a second is the protocol's limit, so this is also the debounce.
            Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in self?.sendBrightness() },
            Timer.scheduledTimer(withTimeInterval: 30, repeats: true) { [weak self] _ in self?.sendTime() },
            Timer.scheduledTimer(withTimeInterval: 15 * 60, repeats: true) { [weak self] _ in self?.refreshWeather() },
        ]
        device.tick()
        refreshWeather()
        if !settings.setupDone { showSetup() }
    }

    // MARK: menu

    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        let status = NSMenuItem(title: device.status, action: nil, keyEquivalent: "")
        status.isEnabled = false
        menu.addItem(status)
        if let t = track, !t.title.isEmpty {
            let now = NSMenuItem(title: "\(t.playing ? "▶" : "❚❚") \(t.title) — \(t.artist)", action: nil, keyEquivalent: "")
            now.isEnabled = false
            menu.addItem(now)
        }
        menu.addItem(.separator())
        menu.addItem(withTitle: "Settings…", action: #selector(openSetup), keyEquivalent: ",").target = self
        menu.addItem(withTitle: "Quit Tiny Mac", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
    }

    @objc private func openSetup() { showSetup() }

    private func showSetup() {
        if setupWindow == nil {
            let view = SetupView(settings: settings, device: device) { [weak self] in
                self?.setupWindow?.close()
                self?.sendConfig()
                self?.refreshWeather()
            }
            let w = NSWindow(contentViewController: NSHostingController(rootView: view))
            w.title = "Tiny Mac"
            w.styleMask = [.titled, .closable]
            w.isReleasedWhenClosed = false
            w.center()
            setupWindow = w
        }
        NSApp.activate(ignoringOtherApps: true)
        setupWindow?.makeKeyAndOrderFront(nil)
    }

    // MARK: sending

    private func poll() {
        let t = player.current()
        track = t
        guard let t else {
            device.send(["type": "now", "title": "", "playing": false])
            return
        }
        if t.id != artTrackID {
            artTrackID = t.id
            artJPEG = nil
            artID = ""
            player.artworkImage(for: t) { [weak self] image in
                guard let self, self.artTrackID == t.id else { return }  // skipped ahead meanwhile
                if let image, let jpeg = ArtEncoder.jpeg(image) {
                    self.artJPEG = jpeg
                    self.artID = ArtEncoder.id(for: jpeg)
                    self.poll()  // the next `now` names it; the board asks for it if it wants it
                }
            }
        }
        device.send([
            "type": "now", "title": String(t.title.prefix(100)), "artist": String(t.artist.prefix(100)),
            "album": String(t.album.prefix(100)), "pos": t.position, "dur": t.duration, "playing": t.playing,
            "art": artID, "player": t.source,
        ])
    }

    /// One chunk per `need_art` on protocol 1; the whole JPEG in one line on 0.
    private func sendArt(from off: Int) {
        guard let jpeg = artJPEG else { return }
        guard device.proto >= 1 else {
            device.send(["type": "art", "id": artID, "jpeg": jpeg.base64EncodedString()])
            return
        }
        guard off >= 0, off < jpeg.count else { return }
        let chunk = jpeg.subdata(in: off..<min(off + 1536, jpeg.count))
        device.send(["type": "art", "id": artID, "size": jpeg.count, "crc": ArtEncoder.crc32(jpeg), "off": off,
                     "data": chunk.base64EncodedString()])
    }

    private func sendBrightness(force: Bool = false) {
        guard device.connected, device.caps.contains("brightness") else { return }
        let (level, source) = brightness.level()
        let msg: [String: Any] = ["type": "brightness", "level": (level * 1000).rounded() / 1000, "source": source,
                                  "screen": brightness.screen]
        let last = sentBrightness["level"] as? Double ?? -1
        guard force || abs(last - (msg["level"] as! Double)) >= 0.01
            || sentBrightness["screen"] as? String != brightness.screen else { return }
        sentBrightness = msg
        device.send(msg)
    }

    private func sendTime() {
        device.send(["type": "time", "epoch": Int(Date().timeIntervalSince1970),
                     "offset": TimeZone.current.secondsFromGMT()])
    }

    /// The LVGL firmware's night dimming. Protocol 1 devices would refuse these
    /// keys, and they follow this Mac's brightness instead.
    private func sendConfig() {
        guard device.proto < 1 else { return }
        device.send(["type": "config", "day_brightness": settings.dayBrightness,
                     "night_brightness": settings.nightBrightness,
                     "night_from": settings.nightFrom, "night_to": settings.nightTo])
    }

    private func sendEverything() {
        sendTime()
        sendConfig()
        if let w = weatherFrame, !device.caps.contains("wifi") { device.send(w) }
        sendBrightness(force: true)
        poll()
    }

    private func refreshWeather() {
        Task { @MainActor in
            guard let frame = await Weather.frame(for: settings) else { return }
            weatherFrame = frame
            if !device.caps.contains("wifi") { device.send(frame) }  // it has its own weather on Wi-Fi
        }
    }
}
