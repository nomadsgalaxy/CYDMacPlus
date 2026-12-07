import Foundation

/// Open-Meteo: free, no API key. Geocoding turns the town name from the setup
/// screen into coordinates once; the forecast is fetched every 15 minutes.
enum Weather {
    struct Place { let name: String; let latitude: Double; let longitude: Double }

    private struct GeoResponse: Decodable {
        struct Result: Decodable { let name: String; let latitude: Double; let longitude: Double; let admin1: String? }
        let results: [Result]?
    }

    private struct Forecast: Decodable {
        struct Current: Decodable { let temperature_2m: Double; let weather_code: Int; let is_day: Int }
        struct Daily: Decodable { let temperature_2m_max: [Double]; let temperature_2m_min: [Double] }
        let current: Current
        let daily: Daily
    }

    static func lookUp(_ town: String) async -> Place? {
        var c = URLComponents(string: "https://geocoding-api.open-meteo.com/v1/search")!
        c.queryItems = [.init(name: "name", value: town), .init(name: "count", value: "1"),
                        .init(name: "language", value: "en"), .init(name: "format", value: "json")]
        guard let url = c.url,
              let data = try? await URLSession.shared.data(from: url).0,
              let r = (try? JSONDecoder().decode(GeoResponse.self, from: data))?.results?.first
        else { return nil }
        return Place(name: r.name, latitude: r.latitude, longitude: r.longitude)
    }

    /// The `weather` frame for the board, or nil if the request failed.
    static func frame(for s: Settings) async -> [String: Any]? {
        guard s.hasPlace else { return nil }
        var c = URLComponents(string: "https://api.open-meteo.com/v1/forecast")!
        c.queryItems = [
            .init(name: "latitude", value: String(s.latitude)),
            .init(name: "longitude", value: String(s.longitude)),
            .init(name: "current", value: "temperature_2m,weather_code,is_day"),
            .init(name: "daily", value: "temperature_2m_max,temperature_2m_min"),
            .init(name: "temperature_unit", value: s.celsius ? "celsius" : "fahrenheit"),
            .init(name: "timezone", value: "auto"),
            .init(name: "forecast_days", value: "1"),
        ]
        guard let url = c.url,
              let data = try? await URLSession.shared.data(from: url).0,
              let f = try? JSONDecoder().decode(Forecast.self, from: data)
        else { return nil }
        return [
            "type": "weather", "place": s.placeName,
            "temp": Int(f.current.temperature_2m.rounded()),
            "hi": Int((f.daily.temperature_2m_max.first ?? 0).rounded()),
            "lo": Int((f.daily.temperature_2m_min.first ?? 0).rounded()),
            "code": f.current.weather_code, "day": f.current.is_day == 1,
        ]
    }
}
