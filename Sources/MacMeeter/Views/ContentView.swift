// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ContentView: View {
    @EnvironmentObject var model: MixerModel

    var body: some View {
        VStack(spacing: Theme.gap) {
            TopBar()
            if !model.driversInstalled { DriverBanner() }
            if let error = model.lastError {
                HStack(spacing: Theme.smallGap) {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundColor(Theme.solo)
                    Text(error).font(.system(size: 12)).foregroundColor(Theme.text)
                    Spacer()
                    Button("Dismiss") { model.lastError = nil }.buttonStyle(.borderless)
                }
                .banner()
            }
            // fixedSize + maxHeight .infinity in PanelBox makes all four panels as tall as the tallest.
            HStack(alignment: .top, spacing: Theme.gap) {
                InputStripView(index: 0, meters: model.meters)
                InputStripView(index: 1, meters: model.meters)
                InputStripView(index: 2, meters: model.meters)
                OutputSectionView(meters: model.meters)
            }
            .fixedSize(horizontal: false, vertical: true)
        }
        .padding(Theme.panelPadding)
        .background(Theme.window)
        .preferredColorScheme(.dark)
        .onAppear { model.applyWindowLevel() }
    }
}

struct TopBar: View {
    @EnvironmentObject var model: MixerModel

    var body: some View {
        HStack(spacing: Theme.gap) {
            Text("MacMeeter")
                .font(.system(size: 15, weight: .semibold))
                .foregroundColor(Theme.text)
            Spacer()
            statusText
            Menu {
                ForEach([128, 256, 512, 1024, 2048], id: \.self) { n in
                    Button {
                        model.setBufferFrames(n)
                    } label: {
                        if n == model.settings.bufferFrames { Label("\(n) samples", systemImage: "checkmark") } else { Text("\(n) samples") }
                    }
                }
            } label: {
                Label("Buffer", systemImage: "timer")
            }
            .menuStyle(.borderlessButton)
            .fixedSize()
            .help("Smaller buffers lower the delay but need more CPU")
            Button {
                model.restartEngine()
            } label: {
                Label("Restart", systemImage: "arrow.clockwise")
            }
            .help("Restart the audio engine (⌘R)")
        }
    }

    private var statusText: some View {
        let s = model.status
        let text: String
        if s.running {
            let khz = s.sampleRate / 1000
            text = String(format: "%g kHz · %ld samples · clock: %@", khz, s.bufferFrames, s.clockDevice)
                + (s.underruns > 0 ? " · \(s.underruns) dropout\(s.underruns == 1 ? "" : "s")" : "")
        } else {
            text = "Engine stopped"
        }
        return HStack(spacing: Theme.smallGap) {
            StatusDot(color: s.running ? Theme.ok : Theme.mute)
            Text(text).font(Theme.mono).foregroundColor(Theme.secondary).lineLimit(1)
        }
    }
}

struct DriverBanner: View {
    @EnvironmentObject var model: MixerModel
    @State private var working = false

    var body: some View {
        HStack(spacing: Theme.gap) {
            Image(systemName: "puzzlepiece.extension.fill").foregroundColor(Theme.secondary)
            VStack(alignment: .leading, spacing: Theme.innerGap) {
                Text("Virtual audio devices are not installed").font(.system(size: 13, weight: .medium)).foregroundColor(Theme.text)
                Text("Install them to get \u{201C}MacMeeter Input\u{201D} and \u{201C}MacMeeter Output\u{201D}. macOS will ask for your password.")
                    .font(.system(size: 12)).foregroundColor(Theme.secondary)
            }
            Spacer()
            Button(working ? "Installing…" : "Install audio driver") { install() }
                .disabled(working)
        }
        .banner()
    }

    private func install() {
        working = true
        model.installDriver { working = false }
    }
}

private extension View {
    /// Full-width message strip, styled like a panel.
    func banner() -> some View {
        padding(Theme.gap)
            .background(RoundedRectangle(cornerRadius: Theme.panelRadius).fill(Theme.panel))
            .overlay(RoundedRectangle(cornerRadius: Theme.panelRadius).strokeBorder(Theme.hairline))
    }
}
