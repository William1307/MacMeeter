// SPDX-License-Identifier: GPL-3.0-or-later
// Meter levels, kept apart from MixerModel so 30 redraws per second only touch meters.
import Foundation
import QuartzCore

struct StereoLevel: Equatable {
    var left: Float = 0   // linear peak, 1.0 = 0 dBFS
    var right: Float = 0
}

/// Displayed level in dB, with a 20 dB/s fall-off and a 1.5 s peak hold.
struct MeterReading: Equatable {
    var db: [Float] = [-90, -90]
    var hold: [Float] = [-90, -90]
    var holdAge: [Double] = [0, 0]
    var clipped = false
}

@MainActor
final class MeterModel: ObservableObject {
    @Published private(set) var strips = [MeterReading](repeating: MeterReading(), count: 3)
    @Published private(set) var buses = [MeterReading](repeating: MeterReading(), count: 2)
    private var lastTime = CACurrentMediaTime()

    static let fallDbPerSecond: Float = 20
    static let holdSeconds = 1.5

    func update(strips newStrips: [StereoLevel], buses newBuses: [StereoLevel]) {
        let now = CACurrentMediaTime()
        let dt = min(now - lastTime, 0.2)
        lastTime = now
        strips = zip(strips, newStrips).map { Self.step($0, $1, dt) }
        buses = zip(buses, newBuses).map { Self.step($0, $1, dt) }
    }

    func resetClip() {
        for i in strips.indices { strips[i].clipped = false }
        for i in buses.indices { buses[i].clipped = false }
    }

    private static func step(_ old: MeterReading, _ level: StereoLevel, _ dt: Double) -> MeterReading {
        var r = old
        for (c, peak) in [level.left, level.right].enumerated() {
            let db = peak > 0 ? 20 * log10(peak) : -90
            r.db[c] = max(db, old.db[c] - fallDbPerSecond * Float(dt))
            if db >= r.hold[c] {
                r.hold[c] = db
                r.holdAge[c] = 0
            } else {
                r.holdAge[c] += dt
                if r.holdAge[c] > holdSeconds { r.hold[c] = r.db[c] }
            }
            if peak >= 1.0 { r.clipped = true }
        }
        return r
    }
}
