// SPDX-License-Identifier: GPL-3.0-or-later
// Input strips (2 hardware + 1 virtual) and the output section.
// Every panel uses the same fixed row heights, so selectors, controls, buttons
// and fader bottoms line up across all four panels.
import MacMeeterEngine
import SwiftUI

struct PanelBox<Content: View>: View {
    var title: String
    @ViewBuilder var content: Content
    var body: some View {
        VStack(spacing: 0) { content }
            .padding(Theme.panelPadding)
            .frame(maxHeight: .infinity, alignment: .top)
            .background(RoundedRectangle(cornerRadius: Theme.panelRadius).fill(Theme.panel))
            .overlay(RoundedRectangle(cornerRadius: Theme.panelRadius).strokeBorder(Theme.hairline))
            .accessibilityElement(children: .contain)
            .accessibilityLabel(title)
    }
}

/// Button column, meter and fader. The button column is as tall as the fader track,
/// so the last button and the fader bottom share one baseline.
struct FaderRow<Buttons: View>: View {
    var reading: MeterReading
    @Binding var gain: Float
    @ViewBuilder var buttons: Buttons

    var body: some View {
        HStack(alignment: .top, spacing: Theme.smallGap) {
            VStack(spacing: 0) { buttons }
                .frame(width: Theme.chipWidth, height: Theme.faderHeight)
            MeterView(reading: reading, height: Theme.faderHeight)
            FaderView(value: $gain, height: Theme.faderHeight)
        }
        .frame(width: Theme.columnWidth)
    }
}

struct StatusDot: View {
    var color: Color
    var body: some View { Circle().fill(color).frame(width: 6, height: 6) }
}

struct DevicePicker: View {
    var placeholder: String
    var selectedUID: String
    var devices: [AudioDevice]
    var connected: Bool
    var hint: String?
    var onSelect: (String) -> Void
    @EnvironmentObject var model: MixerModel

    var body: some View {
        Menu {
            Button("None") { onSelect("") }
            Divider()
            ForEach(devices) { d in
                Button {
                    onSelect(d.uid)
                } label: {
                    if d.uid == selectedUID { Label(d.name, systemImage: "checkmark") } else { Text(d.name) }
                }
            }
        } label: {
            HStack(spacing: Theme.innerGap) {
                StatusDot(color: dotColor)
                Text(title).lineLimit(1).truncationMode(.tail)
            }
            .font(.system(size: 12))
            .foregroundColor(selectedUID.isEmpty ? Theme.muted : Theme.secondary)
        }
        .menuStyle(.borderlessButton)
        .fixedSize(horizontal: false, vertical: true)
        .help(hint.map { "\(title)\n\($0)" } ?? title)   // full name when the label truncates
    }

    private var title: String {
        if selectedUID.isEmpty { return placeholder }
        return model.deviceName(uid: selectedUID) ?? "Missing device"
    }

    private var dotColor: Color {
        if selectedUID.isEmpty { return Theme.outline }
        return connected ? Theme.ok : Theme.mute
    }
}

struct InputStripView: View {
    let index: Int
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    private var isVirtual: Bool { index == 2 }

    var body: some View {
        PanelBox(title: stripName) {
            header
                .frame(height: Theme.headerHeight, alignment: .top)
            Group {
                if isVirtual {
                    HStack(spacing: Theme.gap) {
                        KnobView(title: "Bass", value: model.strip(index, \.eqLow), range: -12...12, step: 1, unit: " dB")
                        KnobView(title: "Mid", value: model.strip(index, \.eqMid), range: -12...12, step: 1, unit: " dB")
                        KnobView(title: "Treble", value: model.strip(index, \.eqHigh), range: -12...12, step: 1, unit: " dB")
                    }
                    .help("3-band equaliser for system sound")
                } else {
                    PadView(x: model.strip(index, \.pan), y: model.strip(index, \.tone))
                }
            }
            .frame(width: Theme.columnWidth, height: Theme.controlHeight)
            .padding(.top, Theme.gap)

            FaderRow(reading: meters.strips[index], gain: model.strip(index, \.gainDb)) {
                // The knob slot is kept on the virtual strip too, so A and B sit at the same height everywhere.
                Group {
                    if isVirtual {
                        Color.clear
                    } else {
                        KnobView(title: "Audibility", value: model.strip(index, \.audibility), range: 0...10, step: 0.5)
                            .help("Compressor and noise gate for voice, 0 = off")
                    }
                }
                .frame(height: Theme.knobSlot, alignment: .top)
                VStack(spacing: Theme.innerGap) {
                    ChipToggle(title: "A", isOn: model.strip(index, \.routeA), tint: Theme.busA, accessibilityName: "Send to bus A")
                    ChipToggle(title: "B", isOn: model.strip(index, \.routeB), tint: Theme.busB, accessibilityName: "Send to bus B")
                }
                .padding(.top, Theme.gap)
                Spacer(minLength: Theme.gap)
                VStack(spacing: Theme.innerGap) {
                    if !isVirtual {
                        ChipToggle(title: "Mono", isOn: model.strip(index, \.mono), tint: Theme.neutralOn)
                    }
                    ChipToggle(title: "Solo", isOn: model.strip(index, \.solo), tint: Theme.solo)
                    ChipToggle(title: "Mute", isOn: model.strip(index, \.mute), tint: Theme.mute)
                }
            }
            .padding(.top, Theme.rowGap)
        }
    }

    /// The name the user typed, for VoiceOver; the default name when empty.
    private var stripName: String {
        let label = model.settings.strips[index].label.trimmingCharacters(in: .whitespaces)
        return label.isEmpty ? MixerModel.stripNames[index] : label
    }

    @ViewBuilder private var header: some View {
        VStack(spacing: Theme.innerGap) {
            TextField(MixerModel.stripNames[index], text: model.stripLabel(index))
                .textFieldStyle(.plain)
                .multilineTextAlignment(.center)
                .font(.system(size: 13, weight: .medium))
                .foregroundColor(Theme.text)
            if isVirtual {
                HStack(spacing: Theme.innerGap) {
                    StatusDot(color: model.status.stripConnected[2] ? Theme.ok : Theme.mute)
                    Text("MacMeeter Input").font(.system(size: 12)).foregroundColor(Theme.secondary)
                }
                .help("Choose \u{201C}MacMeeter Input\u{201D} as the sound output in System Settings > Sound, or in any app, to send audio to this strip.")
            } else {
                DevicePicker(placeholder: "Select input…",
                             selectedUID: model.settings.inputUID[index],
                             devices: model.inputDevices,
                             connected: model.status.stripConnected[index]) { model.setInputDevice(strip: index, uid: $0) }
            }
        }
        .frame(width: Theme.columnWidth)
    }
}

struct BusStripView: View {
    let bus: Int          // 0 = A, 1 = B
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    var body: some View {
        VStack(spacing: Theme.smallGap) {
            // Only the letter carries the bus colour, matching the A and B buttons.
            (Text("Bus ").foregroundColor(Theme.text)
                + Text(bus == 0 ? "A" : "B").foregroundColor(bus == 0 ? Theme.busA : Theme.busB))
                .font(.system(size: 12, weight: .medium))
                .frame(width: Theme.columnWidth, height: Theme.busLabelHeight, alignment: .leading)
            FaderRow(reading: meters.buses[bus], gain: model.busGain(bus)) {
                Spacer(minLength: 0)
                VStack(spacing: Theme.innerGap) {
                    ChipToggle(title: "Mono", isOn: model.busToggle(bus, \.mono, MM_BUS_MONO), tint: Theme.neutralOn)
                    ChipToggle(title: "Mute", isOn: model.busToggle(bus, \.mute, MM_BUS_MUTE), tint: Theme.mute)
                }
            }
        }
        .accessibilityElement(children: .contain)
        .accessibilityLabel(bus == 0 ? "Bus A" : "Bus B")
    }
}

struct OutputSectionView: View {
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    // Same top as the strips' fader rows: header + gap + control row + row gap, less the bus label.
    private static let devicesHeight = Theme.headerHeight + Theme.gap + Theme.controlHeight + Theme.rowGap
        - Theme.busLabelHeight - Theme.smallGap

    var body: some View {
        PanelBox(title: "Outputs") {
            VStack(alignment: .leading, spacing: Theme.innerGap) {
                outputRow(label: "A1", index: 0, hint: "Main output (sets the clock)")
                outputRow(label: "A2", index: 1, hint: "Second output, same mix as A1")
                HStack(spacing: Theme.smallGap) {
                    rowLabel("B1")
                    StatusDot(color: model.status.outputConnected[2] ? Theme.ok : Theme.mute)
                    Text("MacMeeter Output").font(.system(size: 12)).foregroundColor(Theme.secondary)
                }
                .help("Apps such as Discord, Teams or OBS record bus B from \u{201C}MacMeeter Output\u{201D}.")
            }
            .frame(width: Theme.columnWidth * 2 + Theme.busGap, height: Self.devicesHeight, alignment: .topLeading)
            HStack(alignment: .top, spacing: Theme.busGap) {
                BusStripView(bus: 0, meters: meters)
                BusStripView(bus: 1, meters: meters)
            }
        }
    }

    private func rowLabel(_ label: String) -> some View {
        Text(label).font(.system(size: 12, weight: .medium)).foregroundColor(Theme.text).frame(width: 20, alignment: .leading)
    }

    private func outputRow(label: String, index: Int, hint: String) -> some View {
        HStack(spacing: Theme.smallGap) {
            rowLabel(label)
            DevicePicker(placeholder: "Select output…",
                         selectedUID: model.settings.outputUID[index],
                         devices: model.outputDevices,
                         connected: model.status.outputConnected[index],
                         hint: hint) { model.setOutputDevice(index: index, uid: $0) }
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        .help(hint)
    }
}
