import AppKit
import CryptoKit

/// What's playing, read from Music and Spotify with AppleScript.
///
/// We only talk to an app that's already running: `tell application` would
/// otherwise launch it. MediaRemote (the private framework behind the
/// Control Center widget) is only used if you turn it on with
/// `defaults write com.nomadsgalaxy.tinymac useMediaRemote -bool YES`: it sees
/// every player, but Apple has been locking it down (macOS 15.4 and later
/// only answer apps Apple signed), so it's an experiment, not the default.
struct Track: Equatable {
    var source: String      // "Music" or "Spotify"
    var playing: Bool
    var title: String
    var artist: String
    var album: String
    var position: Double    // seconds
    var duration: Double    // seconds
    var id: String          // persistent ID / Spotify URI, used to notice track changes
    var artURL: String?     // Spotify only
}

final class NowPlaying {
    static let apps = ["Music": "com.apple.Music", "Spotify": "com.spotify.client"]
    private var scripts: [String: NSAppleScript] = [:]
    private(set) var lastSource = "Music"
    private let mediaRemote = UserDefaults.standard.bool(forKey: "useMediaRemote") ? MediaRemote() : nil

    private static let readMusic = """
    tell application "Music"
        if player state is stopped then return {"stopped"}
        set t to current track
        set p to 0
        set d to 0
        try
            set p to player position
        end try
        try
            set d to duration of t
        end try
        return {player state as string, name of t, artist of t, album of t, p, d, persistent ID of t}
    end tell
    """

    private static let readSpotify = """
    tell application "Spotify"
        if player state is stopped then return {"stopped"}
        set t to current track
        return {player state as string, name of t, artist of t, album of t, player position, (duration of t) / 1000, id of t, artwork url of t}
    end tell
    """

    private static let musicArtwork = """
    tell application "Music"
        try
            return raw data of artwork 1 of current track
        end try
        return missing value
    end tell
    """

    private func run(_ source: String) -> NSAppleEventDescriptor? {
        let script: NSAppleScript
        if let s = scripts[source] {
            script = s
        } else {
            guard let s = NSAppleScript(source: source) else { return nil }
            scripts[source] = s
            script = s
        }
        var error: NSDictionary?
        let result = script.executeAndReturnError(&error)
        if let error { NSLog("[TinyMac] AppleScript: %@", error) }
        return error == nil ? result : nil
    }

    static func isRunning(_ app: String) -> Bool {
        guard let id = apps[app] else { return false }
        return !NSRunningApplication.runningApplications(withBundleIdentifier: id).isEmpty
    }

    private func read(_ app: String) -> Track? {
        guard NowPlaying.isRunning(app),
              let r = run(app == "Music" ? NowPlaying.readMusic : NowPlaying.readSpotify),
              r.numberOfItems >= 7,
              let state = r.atIndex(1)?.stringValue
        else { return nil }
        func str(_ i: Int) -> String { r.atIndex(i)?.stringValue ?? "" }
        func num(_ i: Int) -> Double {
            // Numbers can come back as text with a decimal comma in some locales.
            guard let d = r.atIndex(i) else { return 0 }
            if let s = d.stringValue, let v = Double(s.replacingOccurrences(of: ",", with: ".")) { return v }
            return d.doubleValue
        }
        return Track(source: app, playing: state == "playing", title: str(2), artist: str(3), album: str(4),
                     position: num(5), duration: num(6), id: str(7),
                     artURL: r.numberOfItems >= 8 ? str(8) : nil)
    }

    /// The track to show: whatever is playing, else the last player that was.
    func current() -> Track? {
        if let mediaRemote {
            mediaRemote.refresh()
            return mediaRemote.latest
        }
        let tracks = ["Music", "Spotify"].compactMap { read($0) }
        if let playing = tracks.first(where: { $0.playing }) {
            lastSource = playing.source
            return playing
        }
        return tracks.first(where: { $0.source == lastSource }) ?? tracks.first
    }

    func artworkImage(for track: Track, completion: @escaping (NSImage?) -> Void) {
        if track.source == "MediaRemote" {
            completion(mediaRemote?.artwork.flatMap { NSImage(data: $0) })
        } else if track.source == "Music" {
            let data = run(NowPlaying.musicArtwork)?.data
            completion(data.flatMap { NSImage(data: $0) })
        } else if let s = track.artURL, let url = URL(string: s) {
            URLSession.shared.dataTask(with: url) { data, _, _ in
                let image = data.flatMap { NSImage(data: $0) }
                DispatchQueue.main.async { completion(image) }
            }.resume()
        } else {
            completion(nil)
        }
    }

    /// playpause / next / prev, sent to the app that's showing on the board.
    func command(_ cmd: String) {
        if let mediaRemote { return mediaRemote.command(cmd) }
        let app = NowPlaying.isRunning(lastSource) ? lastSource
            : ["Music", "Spotify"].first(where: NowPlaying.isRunning)
        guard let app else { return }
        let verb: String
        switch cmd {
        case "playpause": verb = "playpause"
        case "next": verb = "next track"
        case "prev": verb = "previous track"
        default: return
        }
        _ = run("tell application \"\(app)\" to \(verb)")
    }
}

/// Album art for the board: 120x120, centre-cropped, baseline JPEG under 11 KB
/// (the firmware's limit is 12 KB). The board does the black-and-white
/// dithering itself so it can switch to colour without asking again.
enum ArtEncoder {
    static let size = 120

    static func jpeg(_ image: NSImage) -> Data? {
        guard let cg = image.cgImage(forProposedRect: nil, context: nil, hints: nil),
              let ctx = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)
        else { return nil }
        ctx.interpolationQuality = .high
        let w = CGFloat(cg.width), h = CGFloat(cg.height)
        let scale = CGFloat(size) / min(w, h)
        let dw = w * scale, dh = h * scale
        ctx.draw(cg, in: CGRect(x: (CGFloat(size) - dw) / 2, y: (CGFloat(size) - dh) / 2, width: dw, height: dh))
        guard let out = ctx.makeImage() else { return nil }
        let rep = NSBitmapImageRep(cgImage: out)
        // The first quality under 3 KB (what a board with Bluetooth can hold next
        // to its JPEG decoder; dithered to 1 bit, 0.4 looks like 0.8), else the
        // smallest, up to the 11 KB any board takes.
        var best: Data?
        for q in stride(from: 0.7, through: 0.3, by: -0.1) {
            guard let d = rep.representation(using: .jpeg, properties: [.compressionFactor: q]) else { continue }
            best = d
            if d.count <= 3_072 { break }
        }
        return (best?.count ?? .max) <= 11_000 ? best : nil
    }

    /// CRC-32 (the zlib one), for the `art` chunks' `crc`.
    static func crc32(_ data: Data) -> String {
        var c: UInt32 = 0xFFFF_FFFF
        for b in data {
            c ^= UInt32(b)
            for _ in 0..<8 { c = (c >> 1) ^ (0xEDB8_8320 & (0 &- (c & 1))) }
        }
        return String(format: "%08x", c ^ 0xFFFF_FFFF)
    }

    static func id(for jpeg: Data) -> String {
        Insecure.SHA1.hash(data: jpeg).prefix(6).map { String(format: "%02x", $0) }.joined()
    }
}

/// The private MediaRemote framework, looked up at run time. Only used when
/// the useMediaRemote default is on (see NowPlaying).
final class MediaRemote {
    private typealias GetInfo = @convention(c) (DispatchQueue, @escaping @convention(block) (CFDictionary?) -> Void) -> Void
    private typealias SendCommand = @convention(c) (Int32, CFDictionary?) -> Bool
    private let getInfo: GetInfo?
    private let sendCommand: SendCommand?
    private(set) var latest: Track?
    private(set) var artwork: Data?

    init() {
        let h = dlopen("/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote", RTLD_LAZY)
        getInfo = h.flatMap { dlsym($0, "MRMediaRemoteGetNowPlayingInfo") }.map { unsafeBitCast($0, to: GetInfo.self) }
        sendCommand = h.flatMap { dlsym($0, "MRMediaRemoteSendCommand") }.map { unsafeBitCast($0, to: SendCommand.self) }
        if getInfo == nil { NSLog("[TinyMac] MediaRemote isn't available") }
    }

    /// Asks for the current info; `latest` updates a moment later.
    func refresh() {
        getInfo?(DispatchQueue.main) { [weak self] cf in
            guard let self else { return }
            let d = (cf as? [String: Any]) ?? [:]
            func s(_ k: String) -> String { d["kMRMediaRemoteNowPlayingInfo" + k] as? String ?? "" }
            func n(_ k: String) -> Double { (d["kMRMediaRemoteNowPlayingInfo" + k] as? NSNumber)?.doubleValue ?? 0 }
            let title = s("Title")
            guard !title.isEmpty else { self.latest = nil; return }
            var elapsed = n("ElapsedTime")
            if let at = d["kMRMediaRemoteNowPlayingInfoTimestamp"] as? Date, n("PlaybackRate") > 0 {
                elapsed += Date().timeIntervalSince(at)  // ElapsedTime is as of Timestamp
            }
            self.artwork = d["kMRMediaRemoteNowPlayingInfoArtworkData"] as? Data
            self.latest = Track(source: "MediaRemote", playing: n("PlaybackRate") > 0, title: title, artist: s("Artist"),
                                album: s("Album"), position: elapsed, duration: n("Duration"),
                                id: title + "|" + s("Artist") + "|" + s("Album"), artURL: nil)
        }
    }

    func command(_ cmd: String) {
        let code: Int32? = ["playpause": 2, "next": 4, "prev": 5][cmd]  // kMRTogglePlayPause, NextTrack, PreviousTrack
        if let code { _ = sendCommand?(code, nil) }
    }
}
