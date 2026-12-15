// SPDX-License-Identifier: GPL-3.0-or-later
// MacMeeter: a virtual audio mixer for macOS, modelled on Voicemeeter Standard.
// Independent project, not affiliated with VB-Audio.
import AppKit
import MacMeeterEngine
import SwiftUI
import UniformTypeIdentifiers

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    weak var model: MixerModel?

    // The mixer keeps running from the menu bar when its window is closed.
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }

    func applicationWillTerminate(_ notification: Notification) {
        model?.saveNow()
        model?.stopEngine()
    }
}

@main
struct MacMeeterApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var appDelegate
    @StateObject private var model = MixerModel()

    var body: some Scene {
        Window("MacMeeter", id: "main") {
            ContentView()
                .environmentObject(model)
                .onAppear { appDelegate.model = model }
        }
        .windowResizability(.contentSize)
        .commands { MixerCommands(model: model) }

        MenuBarExtra("MacMeeter", systemImage: "slider.vertical.3") {
            MenuBarContent().environmentObject(model)
        }
    }
}

struct MenuBarContent: View {
    @EnvironmentObject var model: MixerModel
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Button("Show Mixer") {
            openWindow(id: "main")
            NSApp.activate(ignoringOtherApps: true)
        }
        Divider()
        Toggle("Mute Hardware Input 1", isOn: model.strip(0, \.mute))
        Toggle("Mute Bus B (what others hear)", isOn: model.busToggle(1, \.mute, MM_BUS_MUTE))
        Divider()
        Button("Restart Audio Engine") { model.restartEngine() }
        Divider()
        Button("Quit MacMeeter") { NSApp.terminate(nil) }
    }
}

@MainActor
struct MixerCommands: Commands {
    @ObservedObject var model: MixerModel

    var body: some Commands {
        CommandGroup(replacing: .newItem) {
            Button("Load Settings…") { loadSettings() }.keyboardShortcut("o")
            Button("Save Settings As…") { saveSettings() }.keyboardShortcut("s", modifiers: [.command, .shift])
            Divider()
            Button("Reset Settings") { model.resetSettings() }
        }
        CommandMenu("Mixer") {
            Button("Restart Audio Engine") { model.restartEngine() }.keyboardShortcut("r")
            Toggle("Always on Top", isOn: Binding(get: { model.settings.alwaysOnTop }, set: { model.setAlwaysOnTop($0) }))
                .keyboardShortcut("t", modifiers: [.command, .option])
            Divider()
            Button("Install Audio Driver…") { model.installDriver() }
            Button("Uninstall Audio Driver…") { model.uninstallDriver() }
            Divider()
            Button("Open Sound Settings…") {
                if let url = URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension") {
                    NSWorkspace.shared.open(url)
                }
            }
        }
    }

    private func loadSettings() {
        let panel = NSOpenPanel()
        panel.allowedContentTypes = [.json]
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url { model.importSettings(from: url) }
    }

    private func saveSettings() {
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.json]
        panel.nameFieldStringValue = "MacMeeter settings.json"
        if panel.runModal() == .OK, let url = panel.url { model.exportSettings(to: url) }
    }
}
