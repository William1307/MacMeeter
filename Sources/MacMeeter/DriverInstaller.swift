// SPDX-License-Identifier: GPL-3.0-or-later
// Installs the two MacMeeter HAL drivers into /Library/Audio/Plug-Ins/HAL.
// macOS asks for an administrator password (the same as any audio driver installer).
import AppKit
import Foundation

enum DriverInstaller {
    static let halDirectory = "/Library/Audio/Plug-Ins/HAL"
    static let driverNames = ["MacMeeterInput.driver", "MacMeeterOutput.driver"]

    /// Drivers shipped inside the app (Contents/Resources/Drivers), or, for `swift run`
    /// during development, the ones built by driver/build_drivers.sh.
    static func bundledDrivers() -> [URL]? {
        var candidates: [URL] = []
        if let res = Bundle.main.resourceURL { candidates.append(res.appendingPathComponent("Drivers")) }
        candidates.append(URL(fileURLWithPath: FileManager.default.currentDirectoryPath).appendingPathComponent("build/drivers"))
        for dir in candidates {
            let urls = driverNames.map { dir.appendingPathComponent($0) }
            if urls.allSatisfy({ FileManager.default.fileExists(atPath: $0.path) }) { return urls }
        }
        return nil
    }

    enum Result {
        case done
        case cancelled
        case failed(String)
    }

    static func install() -> Result {
        guard let drivers = bundledDrivers() else {
            return .failed("The driver files are missing from this copy of MacMeeter. Run driver/build_drivers.sh, or download the DMG again.")
        }
        var script = "set -e; mkdir -p \(sh(halDirectory)); "
        for name in driverNames { script += "rm -rf \(sh(halDirectory + "/" + name)); " }
        for url in drivers { script += "cp -R \(sh(url.path)) \(sh(halDirectory + "/")); " }
        for name in driverNames {
            let dest = sh(halDirectory + "/" + name)
            script += "xattr -dr com.apple.quarantine \(dest) 2>/dev/null || true; chown -R root:wheel \(dest); "
        }
        script += "killall -9 coreaudiod 2>/dev/null || true"
        return runAsAdmin(script)
    }

    static func uninstall() -> Result {
        var script = ""
        for name in driverNames { script += "rm -rf \(sh(halDirectory + "/" + name)); " }
        script += "killall -9 coreaudiod 2>/dev/null || true"
        return runAsAdmin(script)
    }

    /// Single-quotes a string for /bin/sh.
    private static func sh(_ s: String) -> String {
        "'" + s.replacingOccurrences(of: "'", with: "'\\''") + "'"
    }

    private static func runAsAdmin(_ shell: String) -> Result {
        let escaped = shell
            .replacingOccurrences(of: "\\", with: "\\\\")
            .replacingOccurrences(of: "\"", with: "\\\"")
        let source = "do shell script \"\(escaped)\" with administrator privileges"
        var error: NSDictionary?
        NSAppleScript(source: source)?.executeAndReturnError(&error)
        if let error {
            if (error[NSAppleScript.errorNumber] as? Int) == -128 { return .cancelled }
            return .failed(error[NSAppleScript.errorMessage] as? String ?? "Unknown error")
        }
        return .done
    }
}
