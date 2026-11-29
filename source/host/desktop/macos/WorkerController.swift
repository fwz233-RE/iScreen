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
    private static let pairingAccount = "baocode-pairing-link"
    private static let lock = NSLock()
    private static var cachedKey: String?
    private static var loaded = false

    static func saveApiKey(_ key: String) -> Bool {
        let data = Data(key.utf8)
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account
        ]
        guard !key.isEmpty else {
            let status = SecItemDelete(query as CFDictionary)
            guard status == errSecSuccess || status == errSecItemNotFound else { return false }
            lock.lock()
            cachedKey = nil
            loaded = true
            lock.unlock()
            return true
        }
        let update = [kSecValueData as String: data]
        let status = SecItemUpdate(query as CFDictionary, update as CFDictionary)
        if status != errSecItemNotFound && status != errSecSuccess { return false }
        if status == errSecItemNotFound {
            var insert = query
            insert[kSecValueData as String] = data
            insert[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
            guard SecItemAdd(insert as CFDictionary, nil) == errSecSuccess else { return false }
        }
        lock.lock()
        cachedKey = key
        loaded = true
        lock.unlock()
        return true
    }

    static func savePairing(_ pairing: String) -> Bool {
        saveSecret(pairing, account: pairingAccount)
    }

    static func loadPairing() -> String {
        loadSecret(account: pairingAccount)
    }

    static func clearPairing() -> Bool {
        deleteSecret(account: pairingAccount)
    }

    private static func saveSecret(_ value: String, account: String) -> Bool {
        let data = Data(value.utf8)
        let query: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                    kSecAttrService as String: service,
                                    kSecAttrAccount as String: account]
        let update = [kSecValueData as String: data]
        let status = SecItemUpdate(query as CFDictionary, update as CFDictionary)
        if status == errSecSuccess { return true }
        guard status == errSecItemNotFound else { return false }
        var insert = query
        insert[kSecValueData as String] = data
        insert[kSecAttrAccessible as String] = kSecAttrAccessibleWhenUnlockedThisDeviceOnly
        return SecItemAdd(insert as CFDictionary, nil) == errSecSuccess
    }

    private static func loadSecret(account: String) -> String {
        let query: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                    kSecAttrService as String: service,
                                    kSecAttrAccount as String: account,
                                    kSecReturnData as String: true,
                                    kSecMatchLimit as String: kSecMatchLimitOne]
        var result: AnyObject?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let data = result as? Data else { return "" }
        return String(data: data, encoding: .utf8) ?? ""
    }

    private static func deleteSecret(account: String) -> Bool {
        let query: [String: Any] = [kSecClass as String: kSecClassGenericPassword,
                                    kSecAttrService as String: service,
                                    kSecAttrAccount as String: account]
        let status = SecItemDelete(query as CFDictionary)
        return status == errSecSuccess || status == errSecItemNotFound
    }

    static func hasApiKey() -> Bool {
        lock.lock()
        if loaded {
            let present = !(cachedKey ?? "").isEmpty
            lock.unlock()
            return present
        }
        lock.unlock()
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account
        ]
        return SecItemCopyMatching(query as CFDictionary, nil) == errSecSuccess
    }

    /// Reads the secret at most once per launch. Rebuilds change the ad-hoc identity,
    /// so macOS asks again only after the app bundle is replaced.
    static func loadApiKey() -> String {
        lock.lock()
        if loaded {
            let value = cachedKey ?? ""
            lock.unlock()
            return value
        }
        lock.unlock()
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne
        ]
        var result: AnyObject?
        let status = SecItemCopyMatching(query as CFDictionary, &result)
        let value = status == errSecSuccess ? (result as? Data).flatMap { String(data: $0, encoding: .utf8) } ?? "" : ""
        lock.lock()
        cachedKey = value.isEmpty ? nil : value
        loaded = true
        lock.unlock()
        return value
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

    var residentMemoryMB: Double? {
        guard let child = process, child.isRunning else { return nil }
        var info = proc_taskinfo()
        let size = Int32(MemoryLayout<proc_taskinfo>.size)
        guard proc_pidinfo(child.processIdentifier, PROC_PIDTASKINFO, 0, &info, size) == size else { return nil }
        return Double(info.pti_resident_size) / 1048576
    }

    static func hostDirectory() -> URL? {
        let fm = FileManager.default
        var candidates: [URL] = []
        if let override = ProcessInfo.processInfo.environment["ISCREEN_HOST_PATH"], !override.isEmpty {
            candidates.append(URL(fileURLWithPath: override, isDirectory: true))
        }
        if let resources = Bundle.main.resourceURL {
            candidates.append(resources.appendingPathComponent("host", isDirectory: true))
        }
        return candidates.first {
            fm.fileExists(atPath: $0.appendingPathComponent("desktop_worker.py").path)
        }
    }

    private static func bridgeDirectory() -> String? {
        let fm = FileManager.default
        var ancestor = Bundle.main.bundleURL.deletingLastPathComponent()
        for _ in 0..<7 {
            for candidate in [ancestor, ancestor.appendingPathComponent("source/host", isDirectory: true)] {
                if fm.fileExists(atPath: candidate.appendingPathComponent("bin/iscreen_bao_bridge.dart").path) {
                    return candidate.path
                }
            }
            ancestor.deleteLastPathComponent()
        }
        return nil
    }

    private static func makeProcess(host: URL, arguments: [String] = []) -> Process {
        let child = Process()
        child.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        var environment = ProcessInfo.processInfo.environment
        let python = environment["ISCREEN_PYTHON"].flatMap { $0.isEmpty ? nil : $0 } ?? "python3"
        child.arguments = [python, "-s", "-B", "-u", host.appendingPathComponent("desktop_worker.py").path] + arguments
        child.currentDirectoryURL = host
        environment["PATH"] = "/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin:" + (environment["PATH"] ?? "")
        environment["PYTHONPATH"] = Bundle.main.resourceURL?.appendingPathComponent("python").path
        if environment["ISCREEN_BRIDGE_DIR"]?.isEmpty != false {
            environment["ISCREEN_BRIDGE_DIR"] = bridgeDirectory()
        }
        child.environment = environment
        child.standardError = FileHandle.nullDevice
        return child
    }

    struct Discovery: Decodable {
        let ports: [String]
        let paired: Bool
        let default_rules: [RuleConfigItem]
        let mic_endpoint: String?
    }

    static func discover(completion: @escaping (Discovery?) -> Void) {
        DispatchQueue.global(qos: .utility).async {
            let result = readDiscovery()
            DispatchQueue.main.async { completion(result) }
        }
    }

    private static func readDiscovery() -> Discovery? {
        guard let host = hostDirectory() else { return nil }
        let child = makeProcess(host: host, arguments: ["--discover"])
        let output = Pipe()
        child.standardInput = FileHandle.nullDevice
        child.standardOutput = output
        do {
            try child.run()
            let data = output.fileHandleForReading.readDataToEndOfFile()
            child.waitUntilExit()
            guard child.terminationStatus == 0 else { return nil }
            return try JSONDecoder().decode(Discovery.self, from: data)
        } catch {
            return nil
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
        let child = Self.makeProcess(host: host)
        let stdinPipe = Pipe()
        let stdoutPipe = Pipe()
        child.standardInput = stdinPipe
        child.standardOutput = stdoutPipe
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
        onRunningChange?(true)
        onStatus?("starting", "正在启动 iScreen 后台…")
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
