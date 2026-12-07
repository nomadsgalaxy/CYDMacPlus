import Foundation
import Network
import Security

/// A link to the Tiny Mac that carries one JSON message at a time
/// (docs/protocol.md). USB and the old raw socket split on newlines; the
/// WebSocket sends one message per frame.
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

// MARK: - LAN, protocol 0: newline JSON on a raw TCP socket (port 4242)

final class TcpTransport: Transport {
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

// MARK: - LAN, protocol 1: a WebSocket on ws://<device>/ws

final class WebSocketTransport: Transport {
    var onLine: ((String) -> Void)?
    var onClose: (() -> Void)?
    let name = "Wi-Fi"
    private let task: URLSessionWebSocketTask
    private var closed = false

    init(url: URL) {
        task = URLSession.shared.webSocketTask(with: url)
        task.resume()
        receive()
    }

    private func receive() {
        task.receive { [weak self] result in
            DispatchQueue.main.async {
                guard let self else { return }
                switch result {
                case .success(.string(let s)): self.onLine?(s.trimmingCharacters(in: .whitespacesAndNewlines))
                case .success: break
                case .failure: self.close(); return
                }
                self.receive()
            }
        }
    }

    func send(_ line: String) {
        task.send(.string(line)) { _ in }
    }

    func close() {
        guard !closed else { return }
        closed = true
        task.cancel(with: .normalClosure, reason: nil)
        onClose?()
    }
}

// MARK: - Pairing tokens, in the login Keychain

enum Tokens {
    private static let service = "com.nomadsgalaxy.tinymac"

    static func get(_ id: String) -> String? {
        let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service,
                                kSecAttrAccount as String: id, kSecReturnData as String: true]
        var out: CFTypeRef?
        guard SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess, let d = out as? Data else { return nil }
        return String(data: d, encoding: .utf8)
    }

    static func set(_ id: String, _ token: String) {
        let q: [String: Any] = [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: service,
                                kSecAttrAccount as String: id]
        SecItemDelete(q as CFDictionary)
        var add = q
        add[kSecValueData as String] = Data(token.utf8)
        SecItemAdd(add as CFDictionary, nil)
    }
}

// MARK: - Device

/// A Tiny Mac found on the LAN: its address once resolved, and its TXT record.
struct LanDevice {
    var id: String
    var proto: Int
    var endpoint: NWEndpoint
}

/// Finds the Tiny Mac (USB first, then the LAN), keeps the link up and turns
/// messages into callbacks.
final class Device: ObservableObject {
    @Published private(set) var connected = false
    @Published private(set) var status = "Looking for your Tiny Mac…"
    /// A Tiny Mac on the LAN with no token yet. The setup window offers to pair it.
    @Published private(set) var unpaired: LanDevice?
    @Published private(set) var proto = 0
    private(set) var caps: [String] = []

    var onConnect: (() -> Void)?
    var onCommand: ((String) -> Void)?
    var onNeedArt: ((String, Int) -> Void)?

    private var transport: Transport?
    private var openedAt = Date.distantPast
    private var lastHello = Date.distantPast
    private var lastReply = Date.distantPast
    private var portIndex = 0
    private var browser: NWBrowser?
    private var lan: [LanDevice] = []
    private var token: String?

    /// Call every couple of seconds.
    func tick() {
        startBrowsing()  // cheap, and keeps the LAN list fresh for when USB goes away
        let usbPorts = SerialTransport.candidatePorts()
        if let t = transport, !(t is SerialTransport), !usbPorts.isEmpty {
            t.close()  // USB showed up: it wins
        }
        guard let t = transport else {
            open(usbPorts: usbPorts)
            return
        }
        // Opening the port can reset the ESP32, so give it time to boot
        // before the first hello, then keep saying hello until it answers.
        let age = Date().timeIntervalSince(openedAt)
        let firstWait = t is SerialTransport ? 2.5 : 0
        if !connected && age > firstWait && Date().timeIntervalSince(lastHello) > 2 {
            sayHello()
        }
        if !connected && age > 12 {
            t.close()  // wrong port or not our firmware; try the next one
            portIndex += 1
        }
        if connected && Date().timeIntervalSince(lastHello) > 30 {
            sayHello()  // keepalive
        }
        if connected && Date().timeIntervalSince(lastReply) > 75 { t.close() }
    }

    private func sayHello() {
        lastHello = Date()
        var hello: [String: Any] = ["type": "hello", "proto": 1, "host": Host.current().localizedName ?? "Mac",
                                    "app": "tinymac-mac/1.1"]
        if let token, !(transport is SerialTransport) { hello["token"] = token }
        send(hello)
    }

    private func open(usbPorts: [String]) {
        var t: Transport?
        token = nil
        if !usbPorts.isEmpty {
            t = SerialTransport(path: usbPorts[portIndex % usbPorts.count])
        } else if let d = lan.first(where: { $0.proto < 1 || Tokens.get($0.id) != nil }) {
            if d.proto < 1 {
                t = TcpTransport(endpoint: d.endpoint)
            } else {
                token = Tokens.get(d.id)
                resolve(d.endpoint) { [weak self] host, port in
                    guard let self, self.transport == nil,
                          let url = URL(string: "ws://\(host):\(port)/ws") else { return }
                    self.attach(WebSocketTransport(url: url))
                }
                status = "Found your Tiny Mac on Wi-Fi…"
                return
            }
        }
        unpaired = lan.first(where: { $0.proto >= 1 && Tokens.get($0.id) == nil })
        guard let t else {
            status = unpaired != nil ? "Found a Tiny Mac on Wi-Fi. Pair it in Settings."
                : "Plug in your Tiny Mac with its USB cable."
            return
        }
        attach(t)
    }

    private func attach(_ t: Transport) {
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
        let b = NWBrowser(for: .bonjourWithTXTRecord(type: "_tinymac._tcp", domain: nil), using: .tcp)
        b.browseResultsChangedHandler = { [weak self] results, _ in
            self?.lan = results.map { r in
                var txt: [String: String] = [:]
                if case .bonjour(let record) = r.metadata { txt = record.dictionary }
                var name = ""
                if case .service(let n, _, _, _) = r.endpoint { name = n }
                return LanDevice(id: txt["id"] ?? name, proto: Int(txt["proto"] ?? "0") ?? 0, endpoint: r.endpoint)
            }
        }
        b.start(queue: .main)
        browser = b
    }

    /// Bonjour gives a service name; URLSession wants a host and port.
    private func resolve(_ endpoint: NWEndpoint, then: @escaping (String, Int) -> Void) {
        let c = NWConnection(to: endpoint, using: .tcp)
        c.stateUpdateHandler = { state in
            switch state {
            case .ready:
                if case .hostPort(let host, let port) = c.currentPath?.remoteEndpoint {
                    var h = "\(host)"
                    if let pct = h.firstIndex(of: "%") { h = String(h[..<pct]) }  // drop an IPv6 zone
                    if h.contains(":") { h = "[\(h)]" }
                    then(h, Int(port.rawValue))
                }
                c.cancel()
            case .failed: c.cancel()
            default: break
            }
        }
        c.start(queue: .main)
    }

    private func handle(_ line: String) {
        guard line.hasPrefix("{"), let data = line.data(using: .utf8),
              let msg = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let type = msg["type"] as? String
        else { return }  // boot logs and other chatter
        lastReply = Date()
        switch type {
        case "hello":
            if msg["auth"] as? Bool == false {
                status = "Your Tiny Mac forgot this Mac. Pair it again in Settings."
                transport?.close()
                return
            }
            let wasConnected = connected
            connected = true
            proto = msg["proto"] as? Int ?? 0
            caps = msg["caps"] as? [String] ?? []
            status = "Connected over \(transport?.name ?? "USB")"
            if let heap = msg["heap"] as? Int { NSLog("[TinyMac] hello: proto %d, free heap %d", proto, heap) }
            if !wasConnected { onConnect?() }
        case "cmd":
            if let c = msg["cmd"] as? String { onCommand?(c) }
        case "need_art":
            if let id = msg["id"] as? String { onNeedArt?(id, msg["off"] as? Int ?? 0) }
        case "error":
            NSLog("[TinyMac] device refused %@: %@", msg["for"] as? String ?? "?", msg["msg"] as? String ?? "")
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

    var onUSB: Bool { transport is SerialTransport }

    /// Hands Wi-Fi details to the board over the cable it's on right now.
    func sendWifi(ssid: String, password: String) -> Bool {
        guard connected, onUSB else { return false }
        if proto >= 1 {
            send(["type": "config", "wifi_ssid": ssid, "wifi_pass": password])
        } else {
            send(["type": "wifi", "ssid": ssid, "pass": password])
        }
        return true
    }

    // MARK: pairing (docs/protocol.md, "Pairing and security")

    private var pairing: (host: String, port: Int)?

    /// Asks the unpaired Tiny Mac to show a code. Calls back with nil on success.
    func startPairing(done: @escaping (String?) -> Void) {
        guard let d = unpaired else { return done("No unpaired Tiny Mac on the network.") }
        resolve(d.endpoint) { [weak self] host, port in
            self?.pairing = (host, port)
            self?.post(host, port, ["host": Host.current().localizedName ?? "Mac"]) { status, _ in
                done(status == 202 ? nil : "The Tiny Mac didn't start pairing.")
            }
        }
    }

    func finishPairing(code: String, done: @escaping (String?) -> Void) {
        guard let p = pairing else { return done("Start pairing first.") }
        let digits = code.filter(\.isNumber)
        post(p.host, p.port, ["host": Host.current().localizedName ?? "Mac", "code": digits]) { [weak self] status, body in
            guard status == 200, let token = body["token"] as? String, let id = body["id"] as? String else {
                return done(status == 403 ? "That's not the code on the screen." : "Pairing didn't work. Try again.")
            }
            Tokens.set(id, token)
            self?.unpaired = nil
            self?.pairing = nil
            done(nil)
        }
    }

    private func post(_ host: String, _ port: Int, _ body: [String: Any],
                      done: @escaping (Int, [String: Any]) -> Void) {
        guard let url = URL(string: "http://\(host):\(port)/api/pair") else { return done(0, [:]) }
        var r = URLRequest(url: url, timeoutInterval: 5)
        r.httpMethod = "POST"
        r.setValue("application/json", forHTTPHeaderField: "Content-Type")
        r.httpBody = try? JSONSerialization.data(withJSONObject: body)
        URLSession.shared.dataTask(with: r) { data, resp, _ in
            let json = data.flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] } ?? [:]
            DispatchQueue.main.async { done((resp as? HTTPURLResponse)?.statusCode ?? 0, json) }
        }.resume()
    }
}
