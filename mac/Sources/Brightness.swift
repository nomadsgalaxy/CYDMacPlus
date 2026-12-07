import AppKit
import IOKit
import IOKit.graphics

/// This Mac's screen brightness and whether the screen is asleep or locked,
/// for the `brightness` message (docs/protocol.md, "Brightness").
///
/// Apple has no public API for the built-in panel's brightness, so this
/// tries, in order: DisplayServices (private, Apple silicon and recent Intel),
/// CoreDisplay (private, older Intel), then IOKit's IODisplay parameter (public
/// but deprecated, Intel only). Each private symbol is looked up at run time
/// and skipped if it's gone. External monitors over DDC/CI aren't read; they
/// report as 1.0 so the device only follows sleep and lock for them.
final class Brightness {
    private typealias DSGet = @convention(c) (UInt32, UnsafeMutablePointer<Float>) -> Int32
    private typealias CDGet = @convention(c) (UInt32) -> Double
    private let dsGet: DSGet?
    private let cdGet: CDGet?
    private(set) var screen = "on"
    var onChange: (() -> Void)?
    private var observers: [NSObjectProtocol] = []

    init() {
        func sym<T>(_ path: String, _ name: String, _: T.Type) -> T? {
            guard let h = dlopen(path, RTLD_LAZY), let s = dlsym(h, name) else { return nil }
            return unsafeBitCast(s, to: T.self)
        }
        dsGet = sym("/System/Library/PrivateFrameworks/DisplayServices.framework/DisplayServices",
                    "DisplayServicesGetBrightness", DSGet.self)
        cdGet = sym("/System/Library/Frameworks/CoreDisplay.framework/CoreDisplay",
                    "CoreDisplay_Display_GetUserBrightness", CDGet.self)

        let ws = NSWorkspace.shared.notificationCenter
        let dist = DistributedNotificationCenter.default()
        let watch: [(NotificationCenter, Notification.Name, String)] = [
            (ws, NSWorkspace.screensDidSleepNotification, "off"),
            (ws, NSWorkspace.screensDidWakeNotification, "on"),
            (dist, Notification.Name("com.apple.screenIsLocked"), "locked"),
            (dist, Notification.Name("com.apple.screenIsUnlocked"), "on"),
            (dist, Notification.Name("com.apple.screensaver.didstart"), "locked"),
            (dist, Notification.Name("com.apple.screensaver.didstop"), "on"),
        ]
        for (center, name, state) in watch {
            observers.append(center.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                self?.screen = state
                self?.onChange?()
            })
        }
    }

    /// 0…1 and where it came from. The main display only.
    func level() -> (Double, String) {
        let id = CGMainDisplayID()
        guard CGDisplayIsBuiltin(id) != 0 else { return (1.0, "external") }
        var f: Float = 0
        if let dsGet, dsGet(id, &f) == 0 { return (Double(f), "builtin") }
        if let cdGet { return (cdGet(id), "builtin") }
        var service: io_iterator_t = 0
        if IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IODisplayConnect"), &service) == KERN_SUCCESS {
            defer { IOObjectRelease(service) }
            let display = IOIteratorNext(service)
            if display != 0 {
                defer { IOObjectRelease(display) }
                if IODisplayGetFloatParameter(display, 0, kIODisplayBrightnessKey as CFString, &f) == KERN_SUCCESS {
                    return (Double(f), "builtin")
                }
            }
        }
        return (1.0, "builtin")
    }
}
