// SPDX-License-Identifier: GPL-3.0-or-later
// Saved mixer state. Stored as JSON in ~/Library/Application Support/MacMeeter/.
import Foundation

struct StripSettings: Codable, Equatable {
    var gainDb: Float = 0
    var pan: Float = 0          // Intellipan x
    var tone: Float = 0         // Intellipan y
    var eqLow: Float = 0
    var eqMid: Float = 0
    var eqHigh: Float = 0
    var audibility: Float = 0
    var mute = false
    var solo = false
    var mono = false
    var routeA = true
    var routeB = true
    var label: String = ""
}

struct BusSettings: Codable, Equatable {
    var gainDb: Float = 0
    var mute = false
    var mono = false
}

struct MixerSettings: Codable, Equatable {
    var version = 1
    var strips = [StripSettings](repeating: StripSettings(), count: 3)
    var buses = [BusSettings](repeating: BusSettings(), count: 2)
    var inputUID: [String] = ["", ""]       // hardware strips 1 and 2
    var outputUID: [String] = ["", ""]      // A1, A2
    var bufferFrames = 512
    var alwaysOnTop = false

    /// Repairs files written by hand or by another version.
    func normalized() -> MixerSettings {
        var s = self
        while s.strips.count < 3 { s.strips.append(StripSettings()) }
        while s.buses.count < 2 { s.buses.append(BusSettings()) }
        while s.inputUID.count < 2 { s.inputUID.append("") }
        while s.outputUID.count < 2 { s.outputUID.append("") }
        s.strips = Array(s.strips.prefix(3))
        s.buses = Array(s.buses.prefix(2))
        s.bufferFrames = min(max(s.bufferFrames, 64), 2048)
        return s
    }
}

enum SettingsStore {
    static var directory: URL {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        return base.appendingPathComponent("MacMeeter", isDirectory: true)
    }

    static var defaultFile: URL { directory.appendingPathComponent("settings.json") }

    static func load(from url: URL = defaultFile) -> MixerSettings? {
        guard let data = try? Data(contentsOf: url) else { return nil }
        return (try? JSONDecoder().decode(MixerSettings.self, from: data))?.normalized()
    }

    static func save(_ settings: MixerSettings, to url: URL = defaultFile) throws {
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        try encoder.encode(settings).write(to: url, options: .atomic)
    }
}
