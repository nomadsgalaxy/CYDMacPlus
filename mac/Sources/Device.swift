import Foundation
import Network

/// A byte pipe to the Tiny Mac that speaks newline-terminated JSON.
protocol Transport: AnyObject {
    var onLine: ((String) -> Void)? { get set }
    var onClose: (() -> Void)? { get set }
    var name: String { get }
    func send(_ line: String)
    func close()
}

// MARK: - USB serial

/// The CYD's USB chip (CH340) shows up as /dev/cu.usbserial-* with the driver
/// built into macOS 14. termios setup follows tobymarks/esp32-ai-monitor (MIT).
final class SerialTransport: Transport {
    var onLine: ((String) -> Void)?
    var onClose: (() -> Void)?
    let name = "USB"
    private var fd: Int32 = -1
    private let writeQueue = DispatchQueue(label: "tinymac.serial.write")
    private var closed = false

    static func candidatePorts() -> [String] {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: "/dev")) ?? []
        return names.filter {
            $0.hasPrefix("cu.usbserial") || $0.hasPrefix("cu.wchusbserial") || $0.hasPrefix("cu.SLAB_USBtoUART")
        }.sorted().map { "/dev/" + $0 }
    }

    init?(path: String) {
        let fd = Darwin.open(path, O_RDWR | O_NOCTTY | O_NONBLOCK)
        guard fd >= 0 else { return nil }
        _ = ioctl(fd, TIOCEXCL)
        var o = termios()
        tcgetattr(fd, &o)
        cfsetispeed(&o, speed_t(115200))
        cfsetospeed(&o, speed_t(115200))
        o.c_cflag &= ~tcflag_t(PARENB)
        o.c_cflag &= ~tcflag_t(CSTOPB)
        o.c_cflag &= ~tcflag_t(CSIZE)
        o.c_cflag |= tcflag_t(CS8)
        o.c_cflag &= ~tcflag_t(CRTSCTS)
        o.c_cflag |= tcflag_t(CLOCAL | CREAD)
        o.c_lflag &= ~tcflag_t(ICANON | ECHO | ECHOE | ISIG)
        o.c_iflag &= ~tcflag_t(IXON | IXOFF | IXANY | ICRNL)
        o.c_oflag &= ~tcflag_t(OPOST)
        tcsetattr(fd, TCSANOW, &o)
        let flags = fcntl(fd, F_GETFL)
        _ = fcntl(fd, F_SETFL, flags & ~O_NONBLOCK)
        self.fd = fd
        let reader = Thread { [weak self] in self?.readLoop(fd) }
        reader.name = "tinymac.serial.read"
        reader.start()
    }

    private func readLoop(_ fd: Int32) {
        var pending = Data()
        var buf = [UInt8](repeating: 0, count: 1024)
        while true {
            let n = Darwin.read(fd, &buf, buf.count)
            if n <= 0 {
                if n < 0 && errno == EINTR { continue }
                break  // unplugged
            }
            pending.append(contentsOf: buf[0..<n])
            while let nl = pending.firstIndex(of: 0x0A) {
                let lineData = pending[pending.startIndex..<nl]
                pending.removeSubrange(pending.startIndex...nl)
                if let s = String(data: lineData, encoding: .utf8) {
                    let line = s.trimmingCharacters(in: .whitespacesAndNewlines)
                    DispatchQueue.main.async { self.onLine?(line) }
                }
            }
            if pending.count > 64 * 1024 { pending.removeAll() }
        }
        DispatchQueue.main.async { self.close() }
    }

    func send(_ line: String) {
        let data = Data((line + "\n").utf8)
        writeQueue.async { [fd] in
            data.withUnsafeBytes { raw in
                var off = 0
                while off < raw.count {
                    let n = Darwin.write(fd, raw.baseAddress! + off, raw.count - off)
                    if n < 0 { if errno == EINTR { continue }; return }
                    off += n
                }
            }
        }
    }

    func close() {
        guard !closed else { return }
        closed = true
        let fd = self.fd
        writeQueue.async { Darwin.close(fd) }
        onClose?()
    }
}

// MARK: - Wi-Fi (Bonjour _tinymac._tcp on the LAN)

final class WifiTransport: Transport {
    var onLine: ((String) -> Void)?
    var onClose: (() -> Void)?
    let name = "Wi-Fi"
    private let conn: NWConnection
    private var pending = Data()
    private var closed = false

    init(endpoint: NWEndpoint) {
        conn = NWConnection(to: endpoint, using: .tcp)
        conn.stateUpdateHandler = { [weak self] state in
            switch state {
            case .failed, .cancelled: DispatchQueue.main.async { self?.close() }
            default: break
            }
        }
        conn.start(queue: .main)
        receive()
    }

    private func receive() {
        conn.receive(minimumIncompleteLength: 1, maximumLength: 4096) { [weak self] data, _, done, error in
            guard let self else { return }
            if let data { self.pending.append(data) }
            while let nl = self.pending.firstIndex(of: 0x0A) {
                let lineData = self.pending[self.pending.startIndex..<nl]
                self.pending.removeSubrange(self.pending.startIndex...nl)
                if let s = String(data: lineData, encoding: .utf8) {
                    self.onLine?(s.trimmingCharacters(in: .whitespacesAndNewlines))
                }
            }
            if done || error != nil { self.close() } else { self.receive() }
        }
    }

    func send(_ line: String) {
        conn.send(content: Data((line + "\n").utf8), completion: .contentProcessed { _ in })
    }

    func close() {
        guard !closed else { return }
        closed = true
        conn.cancel()
        onClose?()
    }
}

// MARK: - Device

/// Finds the Tiny Mac, keeps the link up and turns lines into callbacks.
final class Device: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var status = "Looking for your Tiny Mac…"

    var onConnect: (() -> Void)?
    var onCommand: ((String) -> Void)?
    var onNeedArt: ((String) -> Void)?

    private var transport: Transport?
    private var openedAt = Date.distantPast
    private var lastHello = Date.distantPast
    private var lastReply = Date.distantPast
    private var portIndex = 0
    private var browser: NWBrowser?
    private var bonjourResults: [NWBrowser.Result] = []

    /// Call every couple of seconds.
    func tick() {
        let wifi = Settings.shared.useWifi
        if let t = transport, (t is WifiTransport) != wifi {
            t.close()  // the user switched between USB and Wi-Fi
        }
        if wifi { startBrowsing() } else { stopBrowsing() }

        guard let t = transport else {
            open(wifi: wifi)
            return
        }
        // Opening the port can reset the ESP32, so give it time to boot
        // before the first hello, then keep saying hello until it answers.
        let age = Date().timeIntervalSince(openedAt)
        if !connected && age > 2.5 && Date().timeIntervalSince(lastHello) > 2 {
            lastHello = Date()
            send(["type": "hello"])
        }
        if !connected && age > 12 {
            t.close()  // wrong port or not our firmware; try the next one
            portIndex += 1
        }
        if connected && Date().timeIntervalSince(lastReply) > 30 {
            send(["type": "hello"])  // still there?
            if Date().timeIntervalSince(lastReply) > 40 { t.close() }
        }
    }

    private func open(wifi: Bool) {
        var t: Transport?
        if wifi {
            if let r = bonjourResults.first { t = WifiTransport(endpoint: r.endpoint) }
        } else {
            let ports = SerialTransport.candidatePorts()
            if !ports.isEmpty { t = SerialTransport(path: ports[portIndex % ports.count]) }
        }
        guard let t else {
            status = wifi ? "Looking for your Tiny Mac on Wi-Fi…" : "Plug in your Tiny Mac with its USB cable."
            return
        }
        t.onLine = { [weak self] line in self?.handle(line) }
        t.onClose = { [weak self, weak t] in
            guard let self, self.transport === t else { return }
            self.transport = nil
            self.connected = false
            self.status = "Lost the connection. Trying again…"
        }
        transport = t
        openedAt = Date()
        lastHello = .distantPast
        status = "Saying hello over \(t.name)…"
    }

    private func startBrowsing() {
        guard browser == nil else { return }
        let b = NWBrowser(for: .bonjour(type: "_tinymac._tcp", domain: nil), using: .tcp)
        b.browseResultsChangedHandler = { [weak self] results, _ in self?.bonjourResults = Array(results) }
        b.start(queue: .main)
        browser = b
    }

    private func stopBrowsing() {
        browser?.cancel()
        browser = nil
        bonjourResults = []
    }

    private func handle(_ line: String) {
        guard line.hasPrefix("{"), let data = line.data(using: .utf8),
              let msg = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let type = msg["type"] as? String
        else { return }  // boot logs and other chatter
        lastReply = Date()
        switch type {
        case "hello":
            let wasConnected = connected
            connected = true
            status = "Connected over \(transport?.name ?? "USB")"
            if let heap = msg["heap"] as? Int { NSLog("[TinyMac] hello: free heap %d, min %d", heap, msg["min_heap"] as? Int ?? 0) }
            if !wasConnected { onConnect?() }
        case "cmd":
            if let c = msg["cmd"] as? String { onCommand?(c) }
        case "need_art":
            if let id = msg["id"] as? String { onNeedArt?(id) }
        default:
            break
        }
    }

    func send(_ obj: [String: Any]) {
        guard let t = transport,
              let data = try? JSONSerialization.data(withJSONObject: obj, options: [.withoutEscapingSlashes]),
              let s = String(data: data, encoding: .utf8)
        else { return }
        t.send(s)
    }

    /// Hands Wi-Fi details to the board over the cable it's on right now.
    func sendWifi(ssid: String, password: String) -> Bool {
        guard connected, transport is SerialTransport else { return false }
        send(["type": "wifi", "ssid": ssid, "pass": password])
        return true
    }
}
