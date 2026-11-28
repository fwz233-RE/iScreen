import Foundation
import Security
import Darwin

struct RuleConfigItem: Codable {
    var id: String
    var text: String
    var enabled: Bool
}

struct WorkerConfiguration: Encodable {
    let pairing: String
    let api_key: String
    let auto_mode_by_screen: Bool
    let manual_mode: String
    let display_awake: Bool
    let session_unlocked: Bool
    let rules: [RuleConfigItem]?
    let notifications_paused: Bool?
    let disabled_sources: [String]?
}

enum KeychainStore {
    private static let service = "dev.tuyaopen.iscreen"
    private static let account = "deepseek-api-key"

    static func saveApiKey(_ key: String) -> Bool {
        let data = Data(key.utf8)
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account
        ]
        SecItemDelete(query as CFDictionary)
        guard !key.isEmpty else { return true }
        var insert = query
        insert[kSecValueData as String] = data
        insert[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
        return SecItemAdd(insert as CFDictionary, nil) == errSecSuccess
    }

    static func loadApiKey() -> String {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var result: AnyObject?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        guard status == errSecSuccess, let data = result as? Data else { return "" }
        return String(data: data, encoding: .utf8) ?? ""
    }
}

final class WorkerController {
    var onEvent: ((String, String, [String: Any]) -> Void)?
    var onStatus: ((String, String) -> Void)?
    var onRunningChange: ((Bool) -> Void)?
    var onStopped: (() -> Void)?

    private var process: Process?
    private var input: Pipe?
    private var runID = UUID()
    private var stopping = false
    private let writes = DispatchQueue(label: "iscreen.worker.stdin")
    var isRunning: Bool { process != nil }

    static func hostDirectory() -> URL? {
        let fm = FileManager.default
        var candidates: [URL] = []
        if let override = ProcessInfo.processInfo.environment["ISCREEN_HOST_PATH"], !override.isEmpty {
            candidates.append(URL(fileURLWithPath: override, isDirectory: true))
        }
        if let resources = Bundle.main.resourceURL {
            candidates.append(resources.appendingPathComponent("host", isDirectory: true))
        }
        var ancestor = Bundle.main.bundleURL.deletingLastPathComponent()
        for _ in 0..<7 {
            candidates.append(ancestor)
            candidates.append(ancestor.appendingPathComponent("source/host", isDirectory: true))
            ancestor.deleteLastPathComponent()
        }
        return candidates.first {
            fm.fileExists(atPath: $0.appendingPathComponent("desktop_worker.py").path)
        }
    }

    func sendCommand(_ command: [String: Any]) {
        guard process != nil, !stopping, let handle = input?.fileHandleForWriting else { return }
        guard var data = try? JSONSerialization.data(withJSONObject: command) else { return }
        data.append(0x0a)
        writes.async {
            try? handle.write(contentsOf: data)
        }
    }

    func start(_ configuration: WorkerConfiguration) {
        guard process == nil else { return }
        guard let host = Self.hostDirectory() else {
            onStatus?("error", "未找到 desktop_worker.py，请检查工程目录或设置 ISCREEN_HOST_PATH。")
            return
        }
        guard var data = try? JSONEncoder().encode(configuration) else {
            onStatus?("error", "无法序列化启动配置。")
            return
        }
        data.append(0x0a)
        let payload = data
        let child = Process()
        let stdinPipe = Pipe()
        let stdoutPipe = Pipe()
        child.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        child.arguments = ["python3", "-u", host.appendingPathComponent("desktop_worker.py").path]
        child.currentDirectoryURL = host
        var environment = ProcessInfo.processInfo.environment
        environment["PATH"] = "/opt/homebrew/bin:/usr/local/bin:" + (environment["PATH"] ?? "/usr/bin:/bin")
        environment["PYTHONUNBUFFERED"] = "1"
        child.environment = environment
        child.standardInput = stdinPipe
        child.standardOutput = stdoutPipe
        child.standardError = FileHandle.nullDevice
        let id = UUID()
        runID = id
        stopping = false
        let secrets = [configuration.pairing, configuration.api_key].filter { !$0.isEmpty }
        child.terminationHandler = { [weak self] finished in
            DispatchQueue.main.async {
                guard let self, self.runID == id else { return }
                self.input?.fileHandleForWriting.closeFile()
                self.input = nil
                self.process = nil
                let requested = self.stopping
                self.stopping = false
                self.onRunningChange?(false)
                self.onStatus?(requested || finished.terminationStatus == 0 ? "stopped" : "error",
                               requested ? "服务已停止" : "后台已退出（状态码 \(finished.terminationStatus)）")
                self.onStopped?()
            }
        }
        do {
            try child.run()
        } catch {
            onStatus?("error", "无法启动 Python 3，请确认已安装 Python 3 与 pyserial。")
            return
        }
        process = child
        input = stdinPipe
        onRunningChange?(true)
        onStatus?("starting", "正在启动 iScreen 后台…")
        writes.async { [weak self] in
            do { try stdinPipe.fileHandleForWriting.write(contentsOf: payload) }
            catch {
                DispatchQueue.main.async {
                    guard let self, self.runID == id, self.process != nil else { return }
                    self.onStatus?("error", "后台标准输入意外关闭。")
                    self.stop()
                }
            }
        }
        DispatchQueue.global(qos: .utility).async { [weak self] in
            var pending = Data()
            let handle = stdoutPipe.fileHandleForReading
            defer { handle.closeFile() }
            while true {
                let chunk = handle.availableData
                if chunk.isEmpty { break }
                pending.append(chunk)
                while let newline = pending.firstIndex(of: 0x0a) {
                    let line = pending.subdata(in: pending.startIndex..<newline)
                    pending.removeSubrange(pending.startIndex...newline)
                    guard let object = try? JSONSerialization.jsonObject(with: line) as? [String: Any],
                          let state = object["state"] as? String,
                          let message = object["message"] as? String else { continue }
                    var safeMessage = message
                    var safeState = state
                    for secret in secrets {
                        safeMessage = safeMessage.replacingOccurrences(of: secret, with: "••••")
                        safeState = safeState.replacingOccurrences(of: secret, with: "••••")
                    }
                    let eventState = String(safeState.prefix(80))
                    let eventMessage = String(safeMessage.prefix(2000))
                    DispatchQueue.main.async {
                        guard let self, self.runID == id, self.process != nil, !self.stopping else { return }
                        self.onStatus?(eventState, eventMessage)
                        self.onEvent?(eventState, eventMessage, object)
                    }
                }
                if pending.count > 1_048_576 {
                    DispatchQueue.main.async {
                        guard let self, self.runID == id, self.process != nil else { return }
                        self.onStatus?("error", "后台返回事件体积超限。")
                        self.stop()
                    }
                    break
                }
            }
        }
    }

    func stop() {
        guard let child = process, !stopping else { return }
        stopping = true
        onStatus?("stopping", "正在停止服务…")
        let id = runID
        if let handle = input?.fileHandleForWriting {
            writes.async { try? handle.write(contentsOf: Data("stop\n".utf8)) }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 5) { [weak self] in
            guard let self, self.runID == id, self.process === child, child.isRunning else { return }
            child.terminate()
            DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
                guard let self, self.runID == id, self.process === child, child.isRunning else { return }
                kill(child.processIdentifier, SIGKILL)
            }
        }
    }
}
