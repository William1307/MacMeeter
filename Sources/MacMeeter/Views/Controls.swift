// SPDX-License-Identifier: GPL-3.0-or-later
// Mixer controls: fader, knob, 2D pad, meter, toggle chip.
// Every control resets to its default on double-click, like the reference.
import AppKit
import SwiftUI

enum Theme {
    // One cool-tinted neutral ramp. Hue is kept for meaning only: bus A/B, mute, solo, meters, status dots.
    static let window = Color(red: 0.071, green: 0.078, blue: 0.090)      // #121417
    static let panel = Color(red: 0.106, green: 0.118, blue: 0.137)       // #1B1E23
    static let well = Color(red: 0.055, green: 0.063, blue: 0.075)        // #0E1013
    static let raised = Color(red: 0.200, green: 0.216, blue: 0.247)      // #33373F fader cap
    static let raisedActive = Color(red: 0.239, green: 0.259, blue: 0.294) // #3D424B cap hovered or dragged
    static let hairline = Color.white.opacity(0.08)
    static let outline = Color.white.opacity(0.14)
    static let hover = Color.white.opacity(0.05)
    static let text = Color(red: 0.910, green: 0.918, blue: 0.929)        // #E8EAED primary
    static let secondary = Color(red: 0.690, green: 0.714, blue: 0.749)   // #B0B6BF
    static let muted = Color(red: 0.561, green: 0.588, blue: 0.627)       // #8F96A0
    static let neutralOn = Color(red: 0.769, green: 0.788, blue: 0.816)   // #C4C9D0 Mono when on
    static let onAccent = window
    static let busA = Color(red: 0.941, green: 0.655, blue: 0.227)        // #F0A73A amber
    static let busB = Color(red: 0.651, green: 0.549, blue: 0.961)        // #A68CF5 violet
    static let mute = Color(red: 0.937, green: 0.357, blue: 0.341)        // #EF5B57
    static let solo = Color(red: 0.949, green: 0.824, blue: 0.294)        // #F2D24B
    static let ok = Color(red: 0.298, green: 0.780, blue: 0.416)          // #4CC76A

    static let mono = Font.system(size: 11, design: .monospaced)

    // Layout, on a 4 px grid.
    static let panelPadding: CGFloat = 16
    static let panelRadius: CGFloat = 12
    static let controlRadius: CGFloat = 6
    static let gap: CGFloat = 12            // between groups
    static let smallGap: CGFloat = 8
    static let innerGap: CGFloat = 4        // inside a group
    static let headerHeight: CGFloat = 40
    static let controlHeight: CGFloat = 80
    static let rowGap: CGFloat = 16         // room for the fader cap and clip LED above the fader row
    static let knobSlot: CGFloat = 72
    static let chipWidth: CGFloat = 52
    static let chipHeight: CGFloat = 24
    // The hardware button column (knob, gap, A/B, gap, Mono/Solo/Mute) has no spare height,
    // so the fader is derived from it and Mute always ends on the fader bottom.
    static let faderHeight: CGFloat = knobSlot + gap + (2 * chipHeight + innerGap) + gap + (3 * chipHeight + 2 * innerGap)
    static let busGap: CGFloat = 24         // between the two bus strips
    static let busLabelHeight: CGFloat = 16
    static let meterWidth: CGFloat = 16
    static let columnWidth: CGFloat = 148   // chip + 8 + meter + 8 + fader (36 track + 4 + 24 scale)
}

/// Typographic minus for printed numbers, so readouts match the fader scale.
private func printed(_ s: String) -> String { s.replacingOccurrences(of: "-", with: "\u{2212}") }

private extension View {
    /// One VoiceOver element that can be stepped up and down.
    func adjustable(_ label: String, value: Binding<Float>, range: ClosedRange<Float>, step: Float, spoken: String) -> some View {
        accessibilityElement(children: .ignore)
            .accessibilityLabel(label)
            .accessibilityValue(spoken)
            .accessibilityAdjustableAction { direction in
                let delta: Float = direction == .increment ? step : (direction == .decrement ? -step : 0)
                value.wrappedValue = min(max(value.wrappedValue + delta, range.lowerBound), range.upperBound)
            }
    }
}

// MARK: - Fader

struct FaderView: View {
    /// dB range of the fader and its printed scale. Meters use it too, so they read against the scale.
    static let scaleRange: ClosedRange<Float> = -60...12
    private static let trackWidth: CGFloat = 36

    @Binding var value: Float            // dB
    var range: ClosedRange<Float> = FaderView.scaleRange
    var defaultValue: Float = 0
    var height: CGFloat = Theme.faderHeight

    @State private var dragStart: Float?
    @State private var hovering = false

    private static let scale: [(db: Float, label: String)] = [
        (12, "+12"), (0, "0"), (-20, "\u{2212}20"), (-40, "\u{2212}40"), (-60, "\u{2212}60"),
    ]

    private var readout: String {
        value <= range.lowerBound ? "\u{2212}inf" : printed(String(format: "%+.1f", value))
    }

    var body: some View {
        VStack(alignment: .leading, spacing: Theme.innerGap) {
            GeometryReader { geo in
                let h = geo.size.height
                HStack(alignment: .top, spacing: Theme.innerGap) {
                    ZStack(alignment: .top) {
                        Capsule().fill(Theme.well)
                            .overlay(Capsule().strokeBorder(Theme.hairline))
                            .frame(width: 4)
                        ForEach(Self.scale, id: \.db) { mark in
                            Rectangle().fill(mark.db == 0 ? Theme.secondary : Theme.outline)
                                .frame(width: mark.db == 0 ? 20 : 12, height: 1)
                                .offset(y: y(for: mark.db, height: h))
                        }
                        RoundedRectangle(cornerRadius: 4)
                            .fill(dragStart != nil || hovering ? Theme.raisedActive : Theme.raised)
                            .overlay(RoundedRectangle(cornerRadius: 4).strokeBorder(Theme.outline))
                            .overlay(Rectangle().fill(Theme.text).frame(width: 20, height: 1))
                            .frame(width: 32, height: 20)
                            .offset(y: y(for: value, height: h) - 10)
                    }
                    .frame(width: Self.trackWidth, height: h)
                    // Printed scale, at the same positions the fader maps these dB values to.
                    ZStack(alignment: .topLeading) {
                        ForEach(Self.scale, id: \.db) { mark in
                            Text(mark.label).font(Theme.mono).foregroundColor(Theme.muted)
                                .frame(width: 24, alignment: .trailing)
                                .position(x: 12, y: y(for: mark.db, height: h))
                        }
                    }
                    .frame(width: 24, height: h)
                }
                .contentShape(Rectangle())
                .onHover { hovering = $0 }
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
                // Reset on the track only, so a double-click on a scale number can't jump the level.
                .gesture(SpatialTapGesture(count: 2).onEnded { if $0.location.x <= Self.trackWidth { value = defaultValue } })
            }
            .frame(width: 64, height: height)
            Text(readout)
                .font(Theme.mono)
                .foregroundColor(Theme.text)
                .frame(width: Self.trackWidth)
        }
        .help("Drag to change, Option-drag for fine steps, double-click for \(Int(defaultValue)) dB")
        .adjustable("Gain", value: $value, range: range, step: 1,
                    spoken: value <= range.lowerBound ? "Off" : String(format: "%+.1f dB", value))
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
    var format: String = "%.1f"
    var step: Float                 // VoiceOver increment
    var unit: String = ""           // spoken after the value, e.g. " dB"

    @State private var dragStart: Float?
    @State private var hovering = false

    var body: some View {
        let t = Double((value - range.lowerBound) / (range.upperBound - range.lowerBound))
        VStack(spacing: Theme.innerGap) {
            ZStack {
                Circle().fill(dragStart != nil || hovering ? Theme.raised : Theme.well)
                Circle().strokeBorder(Theme.hairline)
                Circle()
                    .trim(from: 0, to: 0.75)
                    .stroke(Theme.outline, style: StrokeStyle(lineWidth: 2, lineCap: .round))
                    .rotationEffect(.degrees(135))
                    .padding(3)
                Circle()
                    .trim(from: 0, to: 0.75 * t)
                    .stroke(Theme.secondary, style: StrokeStyle(lineWidth: 2, lineCap: .round))
                    .rotationEffect(.degrees(135))
                    .padding(3)
                Capsule().fill(Theme.text)
                    .frame(width: 2, height: 10)
                    .offset(y: -9)
                    .rotationEffect(.degrees(-135 + 270 * t))
            }
            .frame(width: 36, height: 36)
            .contentShape(Circle())
            .onHover { hovering = $0 }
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
            Text(title).font(.system(size: 11)).foregroundColor(Theme.muted)
            Text(printed(String(format: format, value))).font(Theme.mono).foregroundColor(Theme.secondary)
        }
        .help("\(title): drag up or down, double-click to reset")
        .adjustable(title, value: $value, range: range, step: step,
                    spoken: String(format: format, value) + unit)
    }
}

// MARK: - 2D pad (Intellipan, voice mode)

struct PadView: View {
    @Binding var x: Float     // -0.5 ... 0.5 (pan)
    @Binding var y: Float     // -1 ... 1 (tone: up = brighter)

    var body: some View {
        GeometryReader { geo in
            let w = geo.size.width, h = geo.size.height
            ZStack {
                RoundedRectangle(cornerRadius: Theme.controlRadius).fill(Theme.well)
                RoundedRectangle(cornerRadius: Theme.controlRadius).strokeBorder(Theme.hairline)
                Path { p in
                    p.move(to: CGPoint(x: w / 2, y: 4)); p.addLine(to: CGPoint(x: w / 2, y: h - 4))
                    p.move(to: CGPoint(x: 4, y: h / 2)); p.addLine(to: CGPoint(x: w - 4, y: h / 2))
                }
                .stroke(Theme.outline, lineWidth: 1)
                Text("L").font(.system(size: 11)).foregroundColor(Theme.muted).position(x: 10, y: h / 2 - 10)
                Text("R").font(.system(size: 11)).foregroundColor(Theme.muted).position(x: w - 10, y: h / 2 - 10)
                Text("Bright").font(.system(size: 11)).foregroundColor(Theme.muted).position(x: w / 2 + 24, y: 10)
                Circle().fill(Theme.text)
                    .overlay(Circle().strokeBorder(Theme.well, lineWidth: 2))
                    .frame(width: 12, height: 12)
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
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("Pan and tone")
        .accessibilityValue("Pan \(Int((x * 200).rounded())), tone \(Int((y * 100).rounded()))")
        .accessibilityAdjustableAction { direction in
            let delta: Float = direction == .increment ? 0.05 : (direction == .decrement ? -0.05 : 0)
            x = min(max(x + delta, -0.5), 0.5)
        }
        .accessibilityAction(named: "Brighter") { y = min(y + 0.1, 1) }
        .accessibilityAction(named: "Darker") { y = max(y - 0.1, -1) }
    }
}

// MARK: - Meter

struct MeterView: View {
    var reading: MeterReading
    var height: CGFloat = Theme.faderHeight
    // Same dB-to-height mapping as the fader track (full height, no inset) in FaderRow.
    static let floorDb = FaderView.scaleRange.lowerBound
    static let topDb = FaderView.scaleRange.upperBound

    var body: some View {
        Canvas { ctx, size in
            let barW = (size.width - 2) / 2
            for c in 0..<2 {
                let x = CGFloat(c) * (barW + 2)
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
        .frame(width: Theme.meterWidth, height: height)
        .overlay(alignment: .top) {
            Circle().fill(reading.clipped ? Theme.mute : Theme.well).frame(width: 6, height: 6).offset(y: -10)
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
    var width: CGFloat = Theme.chipWidth
    var accessibilityName: String?

    @State private var hovering = false

    var body: some View {
        let shape = RoundedRectangle(cornerRadius: Theme.controlRadius)
        Button { isOn.toggle() } label: {
            Text(title)
                .font(.system(size: 11, weight: .medium))
                .frame(width: width, height: Theme.chipHeight)
                .foregroundColor(isOn ? Theme.onAccent : Theme.secondary)
                .background(shape.fill(isOn ? tint : (hovering ? Theme.hover : Color.clear)))
                .overlay(shape.strokeBorder(isOn ? tint : Theme.outline))
                .contentShape(shape)
        }
        .buttonStyle(.plain)
        .onHover { hovering = $0 }
        .accessibilityLabel(accessibilityName ?? title)
        .accessibilityValue(isOn ? "On" : "Off")
    }
}
