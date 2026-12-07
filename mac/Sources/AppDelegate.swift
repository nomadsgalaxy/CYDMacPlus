import AppKit
import SwiftUI

final class AppDelegate: NSObject, NSApplicationDelegate, NSMenuDelegate {
    private let settings = Settings.shared
    private let device = Device()
    private let player = NowPlaying()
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
        device.onNeedArt = { [weak self] id in
            guard let self, id == self.artID else { return }
            self.sendArt()
        }

        timers = [
            Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in self?.poll() },
            Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in self?.device.tick() },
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
                    self.sendArt()
                }
            }
        }
        device.send([
            "type": "now", "title": t.title, "artist": t.artist, "album": t.album,
            "pos": t.position, "dur": t.duration, "playing": t.playing, "art": artID,
        ])
    }

    private func sendArt() {
        guard let jpeg = artJPEG else { return }
        device.send(["type": "art", "id": artID, "jpeg": jpeg.base64EncodedString()])
    }

    private func sendTime() {
        device.send(["type": "time", "epoch": Int(Date().timeIntervalSince1970),
                     "offset": TimeZone.current.secondsFromGMT()])
    }

    private func sendConfig() {
        device.send(["type": "config", "day_brightness": settings.dayBrightness,
                     "night_brightness": settings.nightBrightness,
                     "night_from": settings.nightFrom, "night_to": settings.nightTo])
    }

    private func sendEverything() {
        sendTime()
        sendConfig()
        if let w = weatherFrame { device.send(w) }
        sendArt()
        poll()
    }

    private func refreshWeather() {
        Task { @MainActor in
            guard let frame = await Weather.frame(for: settings) else { return }
            weatherFrame = frame
            device.send(frame)
        }
    }
}
