// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ContentView: View {
    @EnvironmentObject var model: MixerModel

    var body: some View {
        VStack(spacing: 10) {
            TopBar()
            if !model.driversInstalled { DriverBanner() }
            if let error = model.lastError {
                HStack {
                    Image(systemName: "exclamationmark.triangle.fill").foregroundColor(Theme.solo)
                    Text(error).font(.system(size: 11)).foregroundColor(Theme.text)
                    Spacer()
                    Button("Dismiss") { model.lastError = nil }.buttonStyle(.borderless)
                }
                .padding(8)
                .background(RoundedRectangle(cornerRadius: 8).fill(Theme.panel))
            }
            HStack(alignment: .top, spacing: 10) {
                InputStripView(index: 0, meters: model.meters)
                InputStripView(index: 1, meters: model.meters)
                InputStripView(index: 2, meters: model.meters)
                OutputSectionView(meters: model.meters)
            }
        }
        .padding(12)
        .background(Theme.window)
        .preferredColorScheme(.dark)
        .onAppear { model.applyWindowLevel() }
    }
}

struct TopBar: View {
    @EnvironmentObject var model: MixerModel

    var body: some View {
        HStack(spacing: 12) {
            Text("MacMeeter")
                .font(.system(size: 16, weight: .heavy, design: .rounded))
                .foregroundColor(Theme.text)
            Text("Standard").font(.system(size: 10, weight: .semibold)).foregroundColor(Theme.dim)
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
                + (s.underruns > 0 ? " · \(s.underruns) dropouts" : "")
        } else {
            text = "Engine stopped"
        }
        return HStack(spacing: 5) {
            Circle().fill(s.running ? Theme.hardware : Theme.mute).frame(width: 7, height: 7)
            Text(text).font(.system(size: 11, design: .monospaced)).foregroundColor(Theme.dim).lineLimit(1)
        }
    }
}

struct DriverBanner: View {
    @EnvironmentObject var model: MixerModel
    @State private var working = false

    var body: some View {
        HStack(spacing: 10) {
            Image(systemName: "puzzlepiece.extension.fill").foregroundColor(Theme.virtual)
            VStack(alignment: .leading, spacing: 2) {
                Text("Virtual audio devices are not installed").font(.system(size: 12, weight: .semibold)).foregroundColor(Theme.text)
                Text("Install them to get \u{201C}MacMeeter Input\u{201D} and \u{201C}MacMeeter Output\u{201D}. macOS will ask for your password.")
                    .font(.system(size: 11)).foregroundColor(Theme.dim)
            }
            Spacer()
            Button(working ? "Installing…" : "Install Audio Driver") { install() }
                .disabled(working)
        }
        .padding(10)
        .background(RoundedRectangle(cornerRadius: 8).fill(Theme.panel))
    }

    private func install() {
        working = true
        model.installDriver { working = false }
    }
}
