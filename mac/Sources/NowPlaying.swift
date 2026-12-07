import AppKit
import CryptoKit

/// What's playing, read from Music and Spotify with AppleScript.
///
/// We only talk to an app that's already running: `tell application` would
/// otherwise launch it. MediaRemote (the private framework behind the
/// Control Center widget) isn't used at all.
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
        let tracks = ["Music", "Spotify"].compactMap { read($0) }
        if let playing = tracks.first(where: { $0.playing }) {
            lastSource = playing.source
            return playing
        }
        return tracks.first(where: { $0.source == lastSource }) ?? tracks.first
    }

    func artworkImage(for track: Track, completion: @escaping (NSImage?) -> Void) {
        if track.source == "Music" {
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
        for q in stride(from: 0.8, through: 0.3, by: -0.1) {
            if let d = rep.representation(using: .jpeg, properties: [.compressionFactor: q]), d.count <= 11_000 {
                return d
            }
        }
        return nil
    }

    static func id(for jpeg: Data) -> String {
        Insecure.SHA1.hash(data: jpeg).prefix(6).map { String(format: "%02x", $0) }.joined()
    }
}
