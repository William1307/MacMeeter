// SPDX-License-Identifier: GPL-3.0-or-later
// Mixer controls: fader, knob, 2D pad, meter, toggle chip.
// Every control resets to its default on double-click, like the reference.
import AppKit
import SwiftUI

enum Theme {
    static let window = Color(red: 0.09, green: 0.10, blue: 0.12)
    static let panel = Color(red: 0.14, green: 0.15, blue: 0.18)
    static let well = Color(red: 0.07, green: 0.075, blue: 0.09)
    static let text = Color(white: 0.88)
    static let dim = Color(white: 0.55)
    static let hardware = Color(red: 0.22, green: 0.74, blue: 0.68)   // teal
    static let virtual = Color(red: 0.62, green: 0.50, blue: 0.95)    // violet
    static let output = Color(red: 0.96, green: 0.68, blue: 0.25)     // amber
    static let mute = Color(red: 0.92, green: 0.30, blue: 0.30)
    static let solo = Color(red: 0.95, green: 0.82, blue: 0.25)
}

// MARK: - Fader

struct FaderView: View {
    @Binding var value: Float            // dB
    var range: ClosedRange<Float> = -60...12
    var defaultValue: Float = 0
    var tint: Color
    var height: CGFloat = 200

    @State private var dragStart: Float?

    var body: some View {
        VStack(spacing: 4) {
            GeometryReader { geo in
                let h = geo.size.height
                let knobY = y(for: value, height: h)
                ZStack(alignment: .top) {
                    Capsule().fill(Theme.well).frame(width: 6)
                        .frame(maxWidth: .infinity)
                    // 0 dB mark
                    Rectangle().fill(Theme.dim.opacity(0.6))
                        .frame(width: 18, height: 1)
                        .offset(y: y(for: 0, height: h))
                    RoundedRectangle(cornerRadius: 4)
                        .fill(LinearGradient(colors: [tint.opacity(0.95), tint.opacity(0.65)], startPoint: .top, endPoint: .bottom))
                        .overlay(Rectangle().fill(Color.black.opacity(0.5)).frame(height: 2))
                        .frame(width: 30, height: 18)
                        .offset(y: knobY - 9)
                        .shadow(radius: 2, y: 1)
                }
                .contentShape(Rectangle())
                .gesture(
                    DragGesture(minimumDistance: 1)
                        .onChanged { g in
                            let start = dragStart ?? value
                            if dragStart == nil { dragStart = value }
                            let span = range.upperBound - range.lowerBound
                            let fine: Float = NSEvent.modifierFlags.contains(.option) ? 0.2 : 1
                            let delta = Float(-g.translation.height / max(h, 1)) * span * fine
                            value = min(max(start + delta, range.lowerBound), range.upperBound)
                        }
                        .onEnded { _ in dragStart = nil }
                )
                .onTapGesture(count: 2) { value = defaultValue }
            }
            .frame(width: 44, height: height)
            Text(value <= range.lowerBound ? "-inf" : String(format: "%+.1f", value))
                .font(.system(size: 10, weight: .medium, design: .monospaced))
                .foregroundColor(Theme.text)
        }
        .help("Drag to change, Option-drag for fine steps, double-click for \(Int(defaultValue)) dB")
    }

    private func y(for v: Float, height: CGFloat) -> CGFloat {
        let t = (v - range.lowerBound) / (range.upperBound - range.lowerBound)
        return height * CGFloat(1 - t)
    }
}

// MARK: - Knob

struct KnobView: View {
    var title: String
    @Binding var value: Float
    var range: ClosedRange<Float>
    var defaultValue: Float = 0
    var tint: Color
    var format: String = "%.1f"

    @State private var dragStart: Float?

    var body: some View {
        let t = Double((value - range.lowerBound) / (range.upperBound - range.lowerBound))
        VStack(spacing: 2) {
            ZStack {
                Circle().fill(Theme.well)
                Circle()
                    .trim(from: 0, to: 0.75 * t)
                    .stroke(tint, style: StrokeStyle(lineWidth: 3, lineCap: .round))
                    .rotationEffect(.degrees(135))
                    .padding(2)
                Capsule().fill(Theme.text)
                    .frame(width: 2, height: 9)
                    .offset(y: -8)
                    .rotationEffect(.degrees(-135 + 270 * t))
            }
            .frame(width: 34, height: 34)
            .contentShape(Circle())
            .gesture(
                DragGesture(minimumDistance: 1)
                    .onChanged { g in
                        let start = dragStart ?? value
                        if dragStart == nil { dragStart = value }
                        let span = range.upperBound - range.lowerBound
                        let delta = Float(-g.translation.height / 150) * span
                        value = min(max(start + delta, range.lowerBound), range.upperBound)
                    }
                    .onEnded { _ in dragStart = nil }
            )
            .onTapGesture(count: 2) { value = defaultValue }
            Text(title).font(.system(size: 9, weight: .semibold)).foregroundColor(Theme.dim)
            Text(String(format: format, value)).font(.system(size: 9, design: .monospaced)).foregroundColor(Theme.text)
        }
        .help("\(title): drag up or down, double-click to reset")
    }
}

// MARK: - 2D pad (Intellipan, voice mode)

struct PadView: View {
    @Binding var x: Float     // -0.5 ... 0.5 (pan)
    @Binding var y: Float     // -1 ... 1 (tone: up = brighter)
    var tint: Color

    var body: some View {
        GeometryReader { geo in
            let w = geo.size.width, h = geo.size.height
            ZStack {
                RoundedRectangle(cornerRadius: 6).fill(Theme.well)
                Path { p in
                    p.move(to: CGPoint(x: w / 2, y: 4)); p.addLine(to: CGPoint(x: w / 2, y: h - 4))
                    p.move(to: CGPoint(x: 4, y: h / 2)); p.addLine(to: CGPoint(x: w - 4, y: h / 2))
                }
                .stroke(Theme.dim.opacity(0.35), lineWidth: 1)
                Text("L").font(.system(size: 8)).foregroundColor(Theme.dim).position(x: 8, y: h / 2 - 7)
                Text("R").font(.system(size: 8)).foregroundColor(Theme.dim).position(x: w - 8, y: h / 2 - 7)
                Text("bright").font(.system(size: 8)).foregroundColor(Theme.dim).position(x: w / 2 + 18, y: 8)
                Circle().fill(tint)
                    .frame(width: 12, height: 12)
                    .shadow(color: tint.opacity(0.8), radius: 4)
                    .position(x: CGFloat(x + 0.5) * w, y: CGFloat(1 - (y + 1) / 2) * h)
            }
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0).onChanged { g in
                    x = min(max(Float(g.location.x / max(w, 1)) - 0.5, -0.5), 0.5)
                    y = min(max(Float(1 - g.location.y / max(h, 1)) * 2 - 1, -1), 1)
                }
            )
            .onTapGesture(count: 2) { x = 0; y = 0 }
        }
        .help("Horizontal: stereo position. Vertical: voice colour. Double-click to centre.")
    }
}

// MARK: - Meter

struct MeterView: View {
    var reading: MeterReading
    var height: CGFloat = 200
    static let floorDb: Float = -60
    static let topDb: Float = 6

    var body: some View {
        Canvas { ctx, size in
            let barW = (size.width - 3) / 2
            for c in 0..<2 {
                let x = CGFloat(c) * (barW + 3)
                let well = CGRect(x: x, y: 0, width: barW, height: size.height)
                ctx.fill(Path(roundedRect: well, cornerRadius: 2), with: .color(Theme.well))
                let level = frac(reading.db[c])
                let top = size.height * (1 - level)
                // green to -12, yellow to 0, red above
                let segments: [(Float, Float, Color)] = [
                    (Self.floorDb, -12, Color(red: 0.25, green: 0.80, blue: 0.40)),
                    (-12, 0, Color(red: 0.95, green: 0.80, blue: 0.25)),
                    (0, Self.topDb, Color(red: 0.95, green: 0.30, blue: 0.25)),
                ]
                for (lo, hi, color) in segments {
                    let segTop = size.height * (1 - frac(hi))
                    let segBottom = size.height * (1 - frac(lo))
                    let y0 = max(segTop, top)
                    if y0 < segBottom {
                        ctx.fill(Path(CGRect(x: x, y: y0, width: barW, height: segBottom - y0)), with: .color(color))
                    }
                }
                let holdY = size.height * (1 - frac(reading.hold[c]))
                if reading.hold[c] > Self.floorDb {
                    ctx.fill(Path(CGRect(x: x, y: holdY, width: barW, height: 2)), with: .color(Theme.text))
                }
            }
            let zero = size.height * (1 - frac(0))
            ctx.fill(Path(CGRect(x: 0, y: zero, width: size.width, height: 1)), with: .color(Color.black.opacity(0.6)))
        }
        .frame(width: 14, height: height)
        .overlay(alignment: .top) {
            Circle().fill(reading.clipped ? Theme.mute : Theme.well).frame(width: 6, height: 6).offset(y: -9)
        }
    }

    private func frac(_ db: Float) -> CGFloat {
        CGFloat(min(max((db - Self.floorDb) / (Self.topDb - Self.floorDb), 0), 1))
    }
}

// MARK: - Toggle chip (A, B, Mute, Solo, Mono)

struct ChipToggle: View {
    var title: String
    @Binding var isOn: Bool
    var tint: Color
    var width: CGFloat = 30

    var body: some View {
        Button { isOn.toggle() } label: {
            Text(title)
                .font(.system(size: 10, weight: .bold))
                .frame(width: width, height: 20)
                .foregroundColor(isOn ? .black : Theme.dim)
                .background(RoundedRectangle(cornerRadius: 4).fill(isOn ? tint : Theme.well))
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(isOn ? tint : Theme.dim.opacity(0.3), lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}
