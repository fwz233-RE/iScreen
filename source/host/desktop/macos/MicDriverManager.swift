import AppKit
import CoreAudio
import Foundation

/// Reads the state of the bundled Core Audio HAL driver and installs it on request.
/// Installation is the only operation that changes the system, and it always asks the
/// user for administrator approval through the standard macOS authorization dialog.
enum MicDriverManager {
    static let bundleIdentifier = "dev.iscreen.virtual-mic"
    static let installedURL = URL(fileURLWithPath: "/Library/Audio/Plug-Ins/HAL/iScreenVirtualMic.driver")

    struct InstallError: Error {
        let message: String
    }

    struct Status: Equatable {
        var bundled = false
        var scriptAvailable = false
        var installed = false
        var loaded = false
        var conflict = false
        var updateAvailable = false
        var installedVersion = ""
        var bundledVersion = ""
    }

    static var bundledURL: URL? {
        Bundle.main.url(forResource: "iScreenVirtualMic", withExtension: "driver", subdirectory: "mic")
    }

    static var installScriptURL: URL? {
        Bundle.main.url(forResource: "install-driver", withExtension: "sh", subdirectory: "mic")
    }

    static func status() -> Status {
        var status = Status()
        let bundled = bundledURL
        status.bundled = bundled != nil
        status.scriptAvailable = installScriptURL != nil
        status.bundledVersion = bundled.flatMap(version(at:)) ?? ""

        let fm = FileManager.default
        if fm.fileExists(atPath: installedURL.path) {
            let identifier = plistValue(at: installedURL, key: "CFBundleIdentifier") as? String ?? ""
            if identifier == bundleIdentifier {
                status.installed = true
                status.installedVersion = version(at: installedURL) ?? ""
                if status.bundled, !status.bundledVersion.isEmpty, status.installedVersion != status.bundledVersion {
                    status.updateAvailable = true
                }
            } else {
                status.conflict = true
            }
        }
        status.loaded = audioInputLoaded()
        return status
    }

    static func install(completion: @escaping (Result<Void, InstallError>) -> Void) {
        guard let script = installScriptURL, let driver = bundledURL else {
            completion(.failure(InstallError(message: "应用包内缺少驱动或安装脚本。")))
            return
        }
        let source = "do shell script \"/bin/bash \" & quoted form of \(appleScriptString(script.path)) "
            + "& \" \" & quoted form of \(appleScriptString(driver.path)) with administrator privileges"
        DispatchQueue.global(qos: .userInitiated).async {
            let process = Process()
            process.executableURL = URL(fileURLWithPath: "/usr/bin/osascript")
            process.arguments = ["-e", source]
            process.standardOutput = FileHandle.nullDevice
            let errors = Pipe()
            process.standardError = errors
            let result: Result<Void, InstallError>
            do {
                try process.run()
                let data = errors.fileHandleForReading.readDataToEndOfFile()
                process.waitUntilExit()
                if process.terminationStatus == 0 {
                    result = .success(())
                } else {
                    let message = String(data: data, encoding: .utf8) ?? "未知错误"
                    result = .failure(InstallError(message: message.contains("(-128)")
                        ? "已取消管理员授权。" : "驱动安装失败：\(message)"))
                }
            } catch {
                result = .failure(InstallError(message: "无法启动驱动安装脚本。"))
            }
            DispatchQueue.main.async { completion(result) }
        }
    }

    private static func version(at url: URL) -> String? {
        plistValue(at: url, key: "CFBundleVersion") as? String
    }

    private static func plistValue(at url: URL, key: String) -> Any? {
        let plist = url.appendingPathComponent("Contents/Info.plist")
        return NSDictionary(contentsOf: plist)?[key]
    }

    private static func audioInputLoaded() -> Bool {
        var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
                                                 mScope: kAudioObjectPropertyScopeGlobal,
                                                 mElement: kAudioObjectPropertyElementMain)
        var size: UInt32 = 0
        guard AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size) == noErr else {
            return false
        }
        let count = Int(size) / MemoryLayout<AudioDeviceID>.size
        guard count > 0 else { return false }
        var devices = [AudioDeviceID](repeating: 0, count: count)
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &address, 0, nil, &size, &devices) == noErr else {
            return false
        }
        return devices.contains { deviceName($0) == "iScreen 麦克风" }
    }

    private static func deviceName(_ device: AudioDeviceID) -> String? {
        var address = AudioObjectPropertyAddress(mSelector: kAudioObjectPropertyName,
                                                 mScope: kAudioObjectPropertyScopeGlobal,
                                                 mElement: kAudioObjectPropertyElementMain)
        var value: Unmanaged<CFString>?
        var size = UInt32(MemoryLayout<Unmanaged<CFString>?>.size)
        guard AudioObjectGetPropertyData(device, &address, 0, nil, &size, &value) == noErr,
              let value else { return nil }
        return value.takeRetainedValue() as String
    }

    private static func appleScriptString(_ value: String) -> String {
        "\"" + value
            .replacingOccurrences(of: "\\", with: "\\\\")
            .replacingOccurrences(of: "\"", with: "\\\"") + "\""
    }
}
