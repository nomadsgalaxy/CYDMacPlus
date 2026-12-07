import Foundation

/// Everything the first-run screen sets, kept in UserDefaults.
final class Settings: ObservableObject {
    static let shared = Settings()
    private let d = UserDefaults.standard

    @Published var setupDone: Bool { didSet { d.set(setupDone, forKey: "setupDone") } }
    @Published var placeName: String { didSet { d.set(placeName, forKey: "placeName") } }
    @Published var latitude: Double { didSet { d.set(latitude, forKey: "latitude") } }
    @Published var longitude: Double { didSet { d.set(longitude, forKey: "longitude") } }
    @Published var celsius: Bool { didSet { d.set(celsius, forKey: "celsius") } }
    @Published var nightFrom: Int { didSet { d.set(nightFrom, forKey: "nightFrom") } }
    @Published var nightTo: Int { didSet { d.set(nightTo, forKey: "nightTo") } }
    @Published var dayBrightness: Int { didSet { d.set(dayBrightness, forKey: "dayBrightness") } }
    @Published var nightBrightness: Int { didSet { d.set(nightBrightness, forKey: "nightBrightness") } }
    @Published var useWifi: Bool { didSet { d.set(useWifi, forKey: "useWifi") } }

    private init() {
        // A local, because self.d can't be read before every property is set.
        let d = UserDefaults.standard
        d.register(defaults: [
            "celsius": Locale.current.measurementSystem != .us,
            "nightFrom": 22, "nightTo": 7, "dayBrightness": 80, "nightBrightness": 10,
        ])
        setupDone = d.bool(forKey: "setupDone")
        placeName = d.string(forKey: "placeName") ?? ""
        latitude = d.double(forKey: "latitude")
        longitude = d.double(forKey: "longitude")
        celsius = d.bool(forKey: "celsius")
        nightFrom = d.integer(forKey: "nightFrom")
        nightTo = d.integer(forKey: "nightTo")
        dayBrightness = d.integer(forKey: "dayBrightness")
        nightBrightness = d.integer(forKey: "nightBrightness")
        useWifi = d.bool(forKey: "useWifi")
    }

    var hasPlace: Bool { !placeName.isEmpty }
}
