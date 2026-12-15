// SPDX-License-Identifier: GPL-3.0-or-later
// Owns the C++ engine and the saved settings. All UI state goes through here.
import AVFoundation
import AppKit
import MacMeeterEngine
import SwiftUI

struct AudioDevice: Identifiable, Hashable {
    let uid: String
    let name: String
    let inputChannels: Int
    let outputChannels: Int
    let sampleRate: Double
    let isVirtual: Bool
    var id: String { uid }
}

struct EngineStatus: Equatable {
    var running = false
    var sampleRate: Double = 0
    var bufferFrames = 0
    var clockDevice = ""
    var stripConnected = [false, false, false]
    var outputConnected = [false, false, false]
    var underruns: UInt32 = 0
}

/// Reads a fixed-size C char array (imported as a tuple) as a String.
func cString<T>(_ tuple: T) -> String {
    withUnsafeBytes(of: tuple) { raw in
        String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
    }
}

@MainActor
final class MixerModel: ObservableObject {
    static let stripNames = ["Hardware Input 1", "Hardware Input 2", "Virtual Input"]

    @Published private(set) var settings: MixerSettings
    @Published private(set) var devices: [AudioDevice] = []
    @Published private(set) var status = EngineStatus()
    @Published private(set) var driversInstalled = false
    @Published var lastError: String?
    let meters: MeterModel

    private let engine: OpaquePointer
    private var saveTask: Task<Void, Never>?
    private var deviceTask: Task<Void, Never>?
    private var meterTimer: Timer?

    var inputDevices: [AudioDevice] { devices.filter { $0.inputChannels > 0 && !$0.isVirtual } }
    var outputDevices: [AudioDevice] { devices.filter { $0.outputChannels > 0 && !$0.isVirtual } }

    init() {
        engine = mm_engine_create()
        meters = MeterModel()
        settings = SettingsStore.load() ?? MixerSettings()
        pushAllParameters()
        refreshDevices()

        let context = Unmanaged.passUnretained(self).toOpaque()
        mm_set_device_change_callback({ ctx in
            guard let ctx else { return }
            let model = Unmanaged<MixerModel>.fromOpaque(ctx).takeUnretainedValue()
            Task { @MainActor in model.scheduleDeviceRefresh() }
        }, context)

        // .common mode keeps meters moving while a menu is open or the window is dragged.
        let timer = Timer(timeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.pollMeters() }
        }
        RunLoop.main.add(timer, forMode: .common)
        meterTimer = timer

        requestMicrophoneThenStart()
    }

    deinit {
        mm_set_device_change_callback(nil, nil)
        mm_engine_destroy(engine)
    }

    // MARK: Engine

    func restartEngine() {
        mm_engine_set_input_device(engine, MM_STRIP_HW1, settings.inputUID[0])
        mm_engine_set_input_device(engine, MM_STRIP_HW2, settings.inputUID[1])
        mm_engine_set_output_device(engine, MM_OUT_A1, settings.outputUID[0])
        mm_engine_set_output_device(engine, MM_OUT_A2, settings.outputUID[1])
        mm_engine_set_buffer_frames(engine, Int32(settings.bufferFrames))
        if mm_engine_start(engine) != 0 {
            lastError = String(cString: mm_engine_last_error(engine))
        } else {
            lastError = nil
        }
        refreshStatus()
    }

    func stopEngine() {
        mm_engine_stop(engine)
        refreshStatus()
    }

    func refreshStatus() {
        var s = mm_engine_status()
        mm_engine_get_status(engine, &s)
        status = EngineStatus(
            running: s.running,
            sampleRate: s.sample_rate,
            bufferFrames: Int(s.buffer_frames),
            clockDevice: cString(s.clock_device),
            stripConnected: [s.strip_connected.0, s.strip_connected.1, s.strip_connected.2],
            outputConnected: [s.output_connected.0, s.output_connected.1, s.output_connected.2],
            underruns: s.underruns
        )
    }

    private func requestMicrophoneThenStart() {
        switch AVCaptureDevice.authorizationStatus(for: .audio) {
        case .notDetermined:
            AVCaptureDevice.requestAccess(for: .audio) { _ in
                Task { @MainActor in self.restartEngine() }
            }
        case .denied, .restricted:
            restartEngine()
            lastError = "MacMeeter cannot hear your microphones. Allow it in System Settings > Privacy & Security > Microphone."
        default:
            restartEngine()
        }
    }

    // MARK: Devices

    func refreshDevices() {
        let count = Int(mm_list_devices(nil, 0))
        var list = [mm_device_info](repeating: mm_device_info(), count: max(count, 1))
        let got = min(Int(mm_list_devices(&list, Int32(list.count))), list.count)
        devices = list.prefix(got).map {
            AudioDevice(uid: cString($0.uid), name: cString($0.name),
                        inputChannels: Int($0.input_channels), outputChannels: Int($0.output_channels),
                        sampleRate: $0.sample_rate, isVirtual: $0.is_virtual)
        }
        driversInstalled = mm_drivers_installed()
    }

    /// Plugging a device fires several notifications: wait for them to settle, refresh
    /// the device menus, then restart the engine only if the change concerns it
    /// (Voicemeeter's "auto restart"). Unrelated devices must not interrupt audio.
    func scheduleDeviceRefresh() {
        deviceTask?.cancel()
        deviceTask = Task { @MainActor [weak self] in
            try? await Task.sleep(nanoseconds: 400_000_000)
            guard let self, !Task.isCancelled else { return }
            self.refreshDevices()
            if mm_engine_needs_restart(self.engine) { self.restartEngine() }
        }
    }

    func deviceName(uid: String) -> String? {
        devices.first { $0.uid == uid }?.name
    }

    func setInputDevice(strip: Int, uid: String) {
        guard strip == 0 || strip == 1 else { return }
        settings.inputUID[strip] = uid
        scheduleSave()
        restartEngine()
    }

    func setOutputDevice(index: Int, uid: String) {
        guard index == 0 || index == 1 else { return }
        settings.outputUID[index] = uid
        scheduleSave()
        restartEngine()
    }

    func setBufferFrames(_ frames: Int) {
        settings.bufferFrames = frames
        scheduleSave()
        restartEngine()
    }

    // MARK: Parameters

    private static let floatParams: [(WritableKeyPath<StripSettings, Float>, mm_strip_param)] = [
        (\.gainDb, MM_STRIP_GAIN_DB), (\.pan, MM_STRIP_PAN), (\.tone, MM_STRIP_TONE),
        (\.eqLow, MM_STRIP_EQ_LOW_DB), (\.eqMid, MM_STRIP_EQ_MID_DB), (\.eqHigh, MM_STRIP_EQ_HIGH_DB),
        (\.audibility, MM_STRIP_AUDIBILITY),
    ]
    private static let boolParams: [(WritableKeyPath<StripSettings, Bool>, mm_strip_param)] = [
        (\.mute, MM_STRIP_MUTE), (\.solo, MM_STRIP_SOLO), (\.mono, MM_STRIP_MONO),
        (\.routeA, MM_STRIP_ROUTE_A), (\.routeB, MM_STRIP_ROUTE_B),
    ]

    private func stripID(_ i: Int) -> mm_strip { mm_strip(rawValue: UInt32(i)) }
    private func busID(_ i: Int) -> mm_bus { mm_bus(rawValue: UInt32(i)) }

    func pushAllParameters() {
        for i in 0..<3 {
            let s = settings.strips[i]
            for (kp, p) in Self.floatParams { mm_strip_set(engine, stripID(i), p, s[keyPath: kp]) }
            for (kp, p) in Self.boolParams { mm_strip_set(engine, stripID(i), p, s[keyPath: kp] ? 1 : 0) }
        }
        for i in 0..<2 {
            let b = settings.buses[i]
            mm_bus_set(engine, busID(i), MM_BUS_GAIN_DB, b.gainDb)
            mm_bus_set(engine, busID(i), MM_BUS_MUTE, b.mute ? 1 : 0)
            mm_bus_set(engine, busID(i), MM_BUS_MONO, b.mono ? 1 : 0)
        }
    }

    func strip(_ i: Int, _ kp: WritableKeyPath<StripSettings, Float>) -> Binding<Float> {
        let param = Self.floatParams.first { $0.0 == kp }!.1
        return Binding(
            get: { self.settings.strips[i][keyPath: kp] },
            set: { v in
                mm_strip_set(self.engine, self.stripID(i), param, v)
                // Store the engine's clamped value so the UI never shows an impossible number.
                self.settings.strips[i][keyPath: kp] = mm_strip_get(self.engine, self.stripID(i), param)
                self.scheduleSave()
            })
    }

    func strip(_ i: Int, _ kp: WritableKeyPath<StripSettings, Bool>) -> Binding<Bool> {
        let param = Self.boolParams.first { $0.0 == kp }!.1
        return Binding(
            get: { self.settings.strips[i][keyPath: kp] },
            set: { v in
                self.settings.strips[i][keyPath: kp] = v
                mm_strip_set(self.engine, self.stripID(i), param, v ? 1 : 0)
                self.scheduleSave()
            })
    }

    func busGain(_ i: Int) -> Binding<Float> {
        Binding(
            get: { self.settings.buses[i].gainDb },
            set: { v in
                mm_bus_set(self.engine, self.busID(i), MM_BUS_GAIN_DB, v)
                self.settings.buses[i].gainDb = mm_bus_get(self.engine, self.busID(i), MM_BUS_GAIN_DB)
                self.scheduleSave()
            })
    }

    func busToggle(_ i: Int, _ kp: WritableKeyPath<BusSettings, Bool>, _ param: mm_bus_param) -> Binding<Bool> {
        Binding(
            get: { self.settings.buses[i][keyPath: kp] },
            set: { v in
                self.settings.buses[i][keyPath: kp] = v
                mm_bus_set(self.engine, self.busID(i), param, v ? 1 : 0)
                self.scheduleSave()
            })
    }

    func stripLabel(_ i: Int) -> Binding<String> {
        Binding(get: { self.settings.strips[i].label },
                set: { self.settings.strips[i].label = $0; self.scheduleSave() })
    }

    // MARK: Driver

    func installDriver(completion: @escaping () -> Void = {}) {
        runDriverAction(DriverInstaller.install, completion: completion)
    }

    func uninstallDriver() {
        runDriverAction(DriverInstaller.uninstall, completion: {})
    }

    private func runDriverAction(_ action: () -> DriverInstaller.Result, completion: @escaping () -> Void) {
        stopEngine()
        switch action() {
        case .done:
            // CoreAudio restarts; give it a moment before looking for the devices again.
            Task { @MainActor in
                try? await Task.sleep(nanoseconds: 2_500_000_000)
                self.refreshDevices()
                self.restartEngine()
                completion()
            }
            return
        case .cancelled:
            break
        case .failed(let message):
            lastError = "Driver installation failed: \(message)"
        }
        restartEngine()
        completion()
    }

    // MARK: Window

    func setAlwaysOnTop(_ on: Bool) {
        settings.alwaysOnTop = on
        scheduleSave()
        applyWindowLevel()
    }

    func applyWindowLevel() {
        for window in NSApp.windows where window.identifier?.rawValue.hasPrefix("main") ?? false || window.title == "MacMeeter" {
            window.level = settings.alwaysOnTop ? .floating : .normal
        }
    }

    // MARK: Settings files

    private func scheduleSave() {
        saveTask?.cancel()
        saveTask = Task { @MainActor [weak self] in
            try? await Task.sleep(nanoseconds: 500_000_000)
            guard let self, !Task.isCancelled else { return }
            self.saveNow()
        }
    }

    func saveNow() {
        do { try SettingsStore.save(settings) } catch { lastError = "Could not save settings: \(error.localizedDescription)" }
    }

    func apply(_ new: MixerSettings) {
        settings = new.normalized()
        pushAllParameters()
        applyWindowLevel()
        scheduleSave()
        restartEngine()
    }

    func resetSettings() { apply(MixerSettings()) }

    func exportSettings(to url: URL) {
        do { try SettingsStore.save(settings, to: url) } catch { lastError = "Could not save \(url.lastPathComponent): \(error.localizedDescription)" }
    }

    func importSettings(from url: URL) {
        guard let s = SettingsStore.load(from: url) else {
            lastError = "\(url.lastPathComponent) is not a MacMeeter settings file."
            return
        }
        apply(s)
    }

    // MARK: Meters

    private func pollMeters() {
        var l: Float = 0, r: Float = 0
        var strips = [StereoLevel]()
        for i in 0..<3 {
            mm_strip_meter(engine, stripID(i), &l, &r)
            strips.append(StereoLevel(left: l, right: r))
        }
        var buses = [StereoLevel]()
        for i in 0..<2 {
            mm_bus_meter(engine, busID(i), &l, &r)
            buses.append(StereoLevel(left: l, right: r))
        }
        meters.update(strips: strips, buses: buses)
        if status.running {
            var s = mm_engine_status()
            mm_engine_get_status(engine, &s)
            if s.underruns != status.underruns { status.underruns = s.underruns }
        }
    }
}
