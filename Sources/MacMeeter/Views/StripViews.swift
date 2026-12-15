// SPDX-License-Identifier: GPL-3.0-or-later
// Input strips (2 hardware + 1 virtual) and the output section.
import MacMeeterEngine
import SwiftUI

struct PanelBox<Content: View>: View {
    var tint: Color
    @ViewBuilder var content: Content
    var body: some View {
        VStack(spacing: 8) { content }
            .padding(10)
            .background(RoundedRectangle(cornerRadius: 10).fill(Theme.panel))
            .overlay(RoundedRectangle(cornerRadius: 10).stroke(tint.opacity(0.35), lineWidth: 1))
    }
}

struct DevicePicker: View {
    var placeholder: String
    var selectedUID: String
    var devices: [AudioDevice]
    var connected: Bool
    var tint: Color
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
            HStack(spacing: 4) {
                Circle().fill(dotColor).frame(width: 6, height: 6)
                Text(title).lineLimit(1).truncationMode(.tail)
            }
            .font(.system(size: 11, weight: .semibold))
            .foregroundColor(selectedUID.isEmpty ? Theme.dim : Theme.text)
        }
        .menuStyle(.borderlessButton)
        .fixedSize(horizontal: false, vertical: true)
    }

    private var title: String {
        if selectedUID.isEmpty { return placeholder }
        return model.deviceName(uid: selectedUID) ?? "Missing device"
    }

    private var dotColor: Color {
        if selectedUID.isEmpty { return Theme.dim.opacity(0.4) }
        return connected ? tint : Theme.mute
    }
}

struct InputStripView: View {
    let index: Int
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    private var isVirtual: Bool { index == 2 }
    private var tint: Color { isVirtual ? Theme.virtual : Theme.hardware }

    var body: some View {
        PanelBox(tint: tint) {
            header
            if isVirtual {
                HStack(spacing: 6) {
                    KnobView(title: "BASS", value: model.strip(index, \.eqLow), range: -12...12, tint: tint)
                    KnobView(title: "MID", value: model.strip(index, \.eqMid), range: -12...12, tint: tint)
                    KnobView(title: "TREBLE", value: model.strip(index, \.eqHigh), range: -12...12, tint: tint)
                }
                .frame(height: 80)
                .help("3-band equaliser for system sound")
            } else {
                PadView(x: model.strip(index, \.pan), y: model.strip(index, \.tone), tint: tint)
                    .frame(width: 150, height: 80)
            }

            HStack(alignment: .top, spacing: 10) {
                VStack(spacing: 6) {
                    if !isVirtual {
                        KnobView(title: "AUDIBILITY", value: model.strip(index, \.audibility), range: 0...10, tint: tint)
                            .help("Compressor and noise gate for voice, 0 = off")
                    }
                    Spacer(minLength: 0)
                    ChipToggle(title: "A", isOn: model.strip(index, \.routeA), tint: Theme.output, width: 40)
                    ChipToggle(title: "B", isOn: model.strip(index, \.routeB), tint: Theme.virtual, width: 40)
                    if !isVirtual {
                        ChipToggle(title: "MONO", isOn: model.strip(index, \.mono), tint: tint, width: 40)
                    }
                    ChipToggle(title: "SOLO", isOn: model.strip(index, \.solo), tint: Theme.solo, width: 40)
                    ChipToggle(title: "MUTE", isOn: model.strip(index, \.mute), tint: Theme.mute, width: 40)
                }
                .frame(height: 230)
                MeterView(reading: meters.strips[index], height: 200)
                    .padding(.top, 10)
                FaderView(value: model.strip(index, \.gainDb), tint: tint, height: 200)
            }
        }
        .frame(width: 180)
    }

    @ViewBuilder private var header: some View {
        VStack(spacing: 2) {
            TextField(MixerModel.stripNames[index], text: model.stripLabel(index))
                .textFieldStyle(.plain)
                .multilineTextAlignment(.center)
                .font(.system(size: 10, weight: .bold))
                .foregroundColor(tint)
            if isVirtual {
                HStack(spacing: 4) {
                    Circle().fill(model.status.stripConnected[2] ? tint : Theme.mute).frame(width: 6, height: 6)
                    Text("MacMeeter Input").font(.system(size: 11, weight: .semibold)).foregroundColor(Theme.text)
                }
                .help("Choose \u{201C}MacMeeter Input\u{201D} as the sound output in System Settings > Sound, or in any app, to send audio to this strip.")
            } else {
                DevicePicker(placeholder: "Select input…",
                             selectedUID: model.settings.inputUID[index],
                             devices: model.inputDevices,
                             connected: model.status.stripConnected[index],
                             tint: tint) { model.setInputDevice(strip: index, uid: $0) }
            }
        }
        .frame(height: 34)
    }
}

struct BusStripView: View {
    let bus: Int          // 0 = A, 1 = B
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    var body: some View {
        let tint = bus == 0 ? Theme.output : Theme.virtual
        VStack(spacing: 6) {
            Text(bus == 0 ? "BUS A" : "BUS B").font(.system(size: 10, weight: .bold)).foregroundColor(tint)
            HStack(alignment: .top, spacing: 8) {
                VStack(spacing: 6) {
                    Spacer(minLength: 0)
                    ChipToggle(title: "MONO", isOn: model.busToggle(bus, \.mono, MM_BUS_MONO), tint: tint, width: 40)
                    ChipToggle(title: "MUTE", isOn: model.busToggle(bus, \.mute, MM_BUS_MUTE), tint: Theme.mute, width: 40)
                }
                .frame(height: 230)
                MeterView(reading: meters.buses[bus], height: 200).padding(.top, 10)
                FaderView(value: model.busGain(bus), tint: tint, height: 200)
            }
        }
    }
}

struct OutputSectionView: View {
    @EnvironmentObject var model: MixerModel
    @ObservedObject var meters: MeterModel

    var body: some View {
        PanelBox(tint: Theme.output) {
            VStack(alignment: .leading, spacing: 6) {
                outputRow(label: "A1", index: 0, hint: "Main output (sets the clock)")
                outputRow(label: "A2", index: 1, hint: "Second output, same mix as A1")
                HStack(spacing: 6) {
                    Text("B1").font(.system(size: 10, weight: .bold)).foregroundColor(Theme.virtual).frame(width: 20)
                    Circle().fill(model.status.outputConnected[2] ? Theme.virtual : Theme.mute).frame(width: 6, height: 6)
                    Text("MacMeeter Output").font(.system(size: 11, weight: .semibold)).foregroundColor(Theme.text)
                }
                .help("Apps such as Discord, Teams or OBS record bus B from \u{201C}MacMeeter Output\u{201D}.")
            }
            .frame(height: 60)
            HStack(alignment: .top, spacing: 18) {
                BusStripView(bus: 0, meters: meters)
                BusStripView(bus: 1, meters: meters)
            }
        }
    }

    private func outputRow(label: String, index: Int, hint: String) -> some View {
        HStack(spacing: 6) {
            Text(label).font(.system(size: 10, weight: .bold)).foregroundColor(Theme.output).frame(width: 20)
            DevicePicker(placeholder: "Select output…",
                         selectedUID: model.settings.outputUID[index],
                         devices: model.outputDevices,
                         connected: model.status.outputConnected[index],
                         tint: Theme.output) { model.setOutputDevice(index: index, uid: $0) }
                .frame(width: 210, alignment: .leading)
        }
        .help(hint)
    }
}
