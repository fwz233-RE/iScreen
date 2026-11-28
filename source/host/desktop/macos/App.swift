import AppKit
import Darwin

private struct StoredNotification: Codable {
    let key: String
    let appID: String
    let appName: String
    let title: String
    let subtitle: String
    let body: String
    let timestamp: Double
}

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate, NSPopoverDelegate {
    private static let micEndpoints: Set<String> = ["iScreen 麦克风"]

    private var statusItem: NSStatusItem!
    private let popover = NSPopover()
    private var settingsWindow: NSWindow?
    private var settingsPage: SharedWebView?
    private var flyoutPage: SharedWebView?
    private var loadedPages = Set<ObjectIdentifier>()
    private var settingsTab: String?
    private var rules: [RuleConfigItem]?
    private var ruleVersion = 1
    private var hasApiKey = false
    private var workerApiKeyLoaded = false
    private var pendingPairing = ""
    private var cloudMessage = ""
    private var voiceMetricsText = "语音待机 · 16 kHz 单声道 PCM · DeepSeek ASR / Stella TTS"
    private var stopping = false

    private let worker = WorkerController()
    private let defaults = UserDefaults.standard
    private let balance = BalanceController()
    private let notifications = NotificationCenterReader()
    private var loginMessage = ""
    private var memoryMessage = ""
    private var lastMemoryInfo = ""
    private var micDriverStatus = MicDriverManager.Status()
    private var micDriverInstalling = false
    private var micDriverMessage = ""
    private var autoDriverCheckDone = false
    private var notificationAuthorized = false
    private var notificationReadError = false
    private var notificationScanInFlight = false
    private var notificationInteractive = false
    private var notificationEpoch = 0
    private var notificationPermissionWatch: Timer?
    private var notificationPermissionDeadline = Date.distantPast
    private var notificationPermissionChecking = false
    private var primeNotifications = true
    private var disabledSources = Set<String>()
    private var discoveredApps: [String: [String: String]] = [:]
    private var liveNotifications: [[String: String]] = []
    private var notificationHistory: [StoredNotification] = []
    private var recentRecords: [[String: Any]] = []
    private var appIconCache: [String: AppIconProfile] = [:]
    private var appIconsSent = Set<String>()
    private var quitting = false
    private var sessionUnlocked = NotificationCenterReader.sessionInteractive
    private var macMicPreference = "wake_word"
    private var macMicEffective = "wake_word"
    private var macMicDevice = ""
    private var macMicEndpoint = ""
    private var macMicCapturing = false
    private var audioDevices: CoreAudioDevices?
    private var displayAwake = CGDisplayIsAsleep(CGMainDisplayID()) == 0
    private var discovering = false
    private var ports: [String] = []
    private var paired = false
    private var connectedPort = ""
    private var statusKind = "idle"
    private var statusMessage = "就绪 · 可启动 USB 圆屏服务"
    private var themeMode = "system"
    private var seedId = "system"

    func applicationDidFinishLaunching(_ notification: Notification) {
        signal(SIGPIPE, SIG_IGN)
        if ProcessInfo.processInfo.arguments.contains("--accessibility-check") {
            // Fresh process: AXIsProcessTrusted is cached per process, so this is how the
            // running app detects a grant made in System Settings without relaunching itself.
            exit(NotificationCenterReader.authorized ? 0 : 1)
        }
        if ProcessInfo.processInfo.arguments.contains("--driver-status") {
            let status = MicDriverManager.status()
            print("bundled=\(status.bundled) script=\(status.scriptAvailable) installed=\(status.installed) "
                  + "loaded=\(status.loaded) update=\(status.updateAvailable) "
                  + "installedVersion=\(status.installedVersion) bundledVersion=\(status.bundledVersion)")
            fflush(stdout)
            exit(0)
        }
        if ProcessInfo.processInfo.arguments.contains("--notification-status") {
            let nc = NSRunningApplication.runningApplications(withBundleIdentifier: "com.apple.notificationcenterui").first
            var report = "trusted=\(NotificationCenterReader.authorized) notificationCenter=\(nc != nil)"
            var done = false
            NotificationCenterReader().scan { result in
                switch result {
                case .denied: report += " result=denied"
                case .unavailable: report += " result=unavailable"
                case .snapshot(let items):
                    report += " result=snapshot items=\(items.count)"
                    for item in items.prefix(5) {
                        report += " [\(item.app_name)|\(item.title)|\(item.body)]"
                    }
                }
                done = true
            }
            let deadline = Date().addingTimeInterval(4)
            while !done && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.05))
            }
            let output = report + (done ? "" : " result=timeout")
            print(output)
            fflush(stdout)
            try? output.write(toFile: "/tmp/iscreen-notification-status.txt", atomically: true, encoding: .utf8)
            exit(done ? 0 : 1)
        }
        NSApp.setActivationPolicy(.accessory)
        themeMode = defaults.string(forKey: "themeMode") ?? "system"
        seedId = defaults.string(forKey: "seedId") ?? "system"
        if let savedMode = defaults.string(forKey: "macMicMode"), ["auto", "sys_mic", "wake_word"].contains(savedMode) {
            macMicPreference = savedMode
        }
        if let saved = defaults.data(forKey: "rules") {
            rules = try? JSONDecoder().decode([RuleConfigItem].self, from: saved)
        }
        hasApiKey = KeychainStore.hasApiKey()
        notificationAuthorized = NotificationCenterReader.authorized
        disabledSources = Set(defaults.stringArray(forKey: "disabledSources") ?? [])
        if let data = defaults.data(forKey: "notificationHistory"),
           let stored = try? JSONDecoder().decode([StoredNotification].self, from: data) {
            notificationHistory = stored
        }
        refreshLiveNotifications()
        balance.onChange = { [weak self] in self?.pushState() }
        setupMenuBar()
        observeDesktop()
        refreshMicDriverStatus(force: true)
        audioDevices = CoreAudioDevices { [weak self] in
            self?.refreshMicDriverStatus(force: true)
            self?.refreshDiscovery()
        }
        Timer.scheduledTimer(withTimeInterval: 2.5, repeats: true) { [weak self] _ in
            self?.recheckDesktopSession()
            self?.refreshMicDriverStatus()
            self?.refreshMemoryInfo()
            self?.scanNotifications()
        }
        worker.onStatus = { [weak self] state, text in self?.updateWorkerStatus(state, text: text) }
        worker.onEvent = { [weak self] state, _, fields in self?.updateWorkerEvent(state, fields: fields) }
        worker.onRunningChange = { [weak self] running in
            guard let self else { return }
            self.invalidateNotificationScan()
            if !running {
                self.connectedPort = ""
                self.workerApiKeyLoaded = false
                self.resetMicState()
                self.appIconsSent.removeAll()
                self.stopping = false
                self.trimHostMemory()
                self.refreshDiscovery()
            } else {
                self.refreshWorkerApiKey()
                self.refreshDiscovery()
            }
            self.pushState()
        }
        worker.onStopped = { [weak self] in
            if self?.quitting == true { NSApp.reply(toApplicationShouldTerminate: true) }
        }
        let arguments = ProcessInfo.processInfo.arguments
        if !arguments.contains("--settings") || arguments.contains("--start-service") {
            // A normal launch resumes the local service, including without cloud credentials.
            startService()
        }
        if arguments.contains("--settings") {
            openSettings()
        }
    }

    func applicationDidBecomeActive(_ notification: Notification) {
        scanNotifications()
        refreshWorkerApiKey()
        pushState()
        guard !autoDriverCheckDone else { return }
        autoDriverCheckDone = true
        refreshMicDriverStatus(force: true)
        if micDriverStatus.bundled && (!micDriverStatus.installed || micDriverStatus.updateAvailable) {
            installMicDriver()
        }
    }

    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        openSettings()
        return false
    }

    private func setupMenuBar() {
        let main = NSMenu()
        let editItem = NSMenuItem(title: "Edit", action: nil, keyEquivalent: "")
        let edit = NSMenu(title: "Edit")
        edit.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        edit.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        editItem.submenu = edit
        main.addItem(editItem)
        NSApp.mainMenu = main

        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        let button = statusItem.button
        if let icon = NSImage(systemSymbolName: "circle.grid.cross.fill", accessibilityDescription: "iScreen") {
            icon.isTemplate = true
            button?.image = icon
        } else {
            button?.title = "iScreen"
        }
        button?.toolTip = "iScreen"
        button?.target = self
        button?.action = #selector(toggleFlyout)
        popover.behavior = .transient
        popover.delegate = self
    }

    private func makePage(_ kind: SharedWebView.Page) -> SharedWebView? {
        guard let page = SharedWebView(page: kind) else {
            showUIError()
            return nil
        }
        page.onMessage = { [weak self, weak page] payload in
            guard let self, let page else { return }
            self.handleMessage(payload, from: page)
        }
        page.onLoadError = { [weak self, weak page] in
            if let page { self?.loadedPages.remove(ObjectIdentifier(page)) }
            self?.showUIError()
        }
        return page
    }

    private func showUIError() {
        let alert = NSAlert()
        alert.messageText = "无法加载 iScreen 界面"
        alert.informativeText = "请重新构建应用，确认应用包含共享界面资源。"
        alert.runModal()
    }

    private func openSettings(tab: String? = nil) {
        popover.performClose(nil)
        memoryMessage = ""
        if let tab { settingsTab = tab }
        if settingsWindow == nil {
            guard let page = makePage(.settings) else { return }
            let win = NSWindow(contentRect: NSRect(origin: .zero, size: page.page.initialSize),
                               styleMask: [.titled, .closable, .miniaturizable, .resizable, .fullSizeContentView],
                               backing: .buffered, defer: false)
            win.title = "iScreen"
            win.titleVisibility = .hidden
            win.titlebarAppearsTransparent = true
            win.isMovableByWindowBackground = true
            win.minSize = NSSize(width: 780, height: 460)
            win.isReleasedWhenClosed = false
            win.delegate = self
            win.contentViewController = page
            settingsWindow = win
            settingsPage = page
            win.center()
        }
        NSApp.activate(ignoringOtherApps: true)
        if settingsWindow?.isMiniaturized == true { settingsWindow?.deminiaturize(nil) }
        settingsWindow?.makeKeyAndOrderFront(nil)
        deliverSettingsTab()
        refreshDiscovery()
    }

    func windowWillClose(_ notification: Notification) {
        if let settingsPage { loadedPages.remove(ObjectIdentifier(settingsPage)) }
        settingsWindow?.contentViewController = nil
        settingsWindow = nil
        settingsPage = nil
        memoryMessage = "设置窗口已释放；后台继续运行。"
        trimHostMemory()
        pushState()
    }

    @objc private func toggleFlyout() {
        if popover.isShown {
            popover.performClose(nil)
            return
        }
        guard let button = statusItem.button, let page = makePage(.flyout) else { return }
        flyoutPage = page
        popover.contentSize = page.page.initialSize
        popover.contentViewController = page
        popover.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        refreshDiscovery()
    }

    func popoverDidClose(_ notification: Notification) {
        if let flyoutPage { loadedPages.remove(ObjectIdentifier(flyoutPage)) }
        popover.contentViewController = nil
        flyoutPage = nil
    }

    private func deliverSettingsTab() {
        guard let page = settingsPage, loadedPages.contains(ObjectIdentifier(page)), let tab = settingsTab else { return }
        page.send(["type": "tab", "tab": tab])
        settingsTab = nil
    }

    private func refreshDiscovery() {
        guard !discovering, !quitting else { return }
        discovering = true
        pushState()
        WorkerController.discover { [weak self] result in
            guard let self else { return }
            self.discovering = false
            if let result {
                self.ports = result.ports
                self.macMicDevice = Self.micEndpointName(result.mic_endpoint)
                if self.rules == nil { self.rules = result.default_rules }
                if !self.worker.isRunning { self.paired = result.paired }
                if self.statusKind == "discovery-error" {
                    self.setStatus("idle", "USB 检测完成")
                    return
                }
            } else if !self.worker.isRunning && self.statusKind == "idle" {
                self.setStatus("discovery-error", "USB 检测失败：请确认已安装 Python 3 并重新构建 iScreen。")
                return
            }
            self.pushState()
        }
    }

    private func handleMessage(_ payload: [String: Any], from page: SharedWebView) {
        guard page === settingsPage || page === flyoutPage, let command = payload["cmd"] as? String else { return }
        if command == "ui_ready" {
            loadedPages.insert(ObjectIdentifier(page))
            sendState(to: page)
            deliverSettingsTab()
            return
        }
        guard loadedPages.contains(ObjectIdentifier(page)) else { return }
        switch command {
        case "open_settings" where page.page == .flyout:
            openSettings()
        case "exit_app" where page.page == .flyout:
            NSApp.terminate(nil)
        case "fit_flyout_height" where page.page == .flyout:
            if let pixels = payload["physicalHeight"] as? Double, pixels.isFinite {
                let scale = statusItem.button?.window?.backingScaleFactor ?? 1
                let limit = (statusItem.button?.window?.screen?.visibleFrame.height ?? 800) - 24
                let height = min(max(180, pixels / scale), limit)
                if abs(popover.contentSize.height - height) > 2 { popover.contentSize.height = height }
            }
        case "fit_home_height" where page.page == .settings:
            if let win = settingsWindow, !win.isZoomed,
               let pixels = payload["physicalHeight"] as? Double, pixels.isFinite {
                let limit = (win.screen?.visibleFrame.height ?? 800) - 40
                let height = min(max(win.minSize.height, pixels / win.backingScaleFactor), limit)
                var frame = win.frame
                frame.origin.y += frame.height - height
                frame.size.height = height
                win.setFrame(frame, display: true)
            }
        case "start_service":
            startService()
        case "stop_service":
            guard worker.isRunning, !stopping else { return }
            stopping = true
            invalidateNotificationScan()
            worker.stop()
        case "discover_usb" where page.page == .settings:
            refreshDiscovery()
        case "install_mic_driver" where page.page == .settings:
            installMicDriver()
        case "set_theme" where page.page == .settings:
            guard let mode = payload["themeMode"] as? String, ["system", "light", "dark"].contains(mode),
                  let seed = payload["seedId"] as? String,
                  ["system", "iris", "terracotta", "jade", "ocean", "amber"].contains(seed) else { return }
            themeMode = mode
            seedId = seed
            defaults.set(mode, forKey: "themeMode")
            defaults.set(seed, forKey: "seedId")
            pushState()
        case "save_credentials" where page.page == .settings:
            saveCredentials(payload)
        case "refresh_balance" where page.page == .settings:
            if hasApiKey { balance.refresh(force: payload["force"] as? Bool ?? false, key: KeychainStore.loadApiKey) }
        case "select_work_mode":
            if let mode = payload["mode"] as? String, ["sys_mic", "wake_word"].contains(mode) {
                setMicPreference(mode)
            }
        case "set_toggle":
            guard let enabled = payload["value"] as? Bool else { return }
            switch payload["key"] as? String {
            case "autoModeByScreen" where enabled:
                setMicPreference("auto")
            case "autoStart" where page.page == .settings:
                do {
                    try LoginItem.setEnabled(enabled)
                    loginMessage = ""
                } catch {
                    loginMessage = "无法\(enabled ? "添加" : "移除")登录项，请检查「系统设置 → 通用 → 登录项」。"
                }
                pushState()
            default: break
            }
        case "request_notif_perm" where page.page == .settings:
            NotificationCenterReader.requestPermission()
            watchNotificationPermission()
            scanNotifications()
        case "scan_notifs" where page.page == .settings:
            scanNotifications()
        case "trim_memory" where page.page == .settings:
            memoryMessage = "正在清理可回收内存…"
            trimHostMemory()
            if worker.isRunning, !stopping {
                worker.sendCommand(["cmd": "trim_memory"])
            } else {
                memoryMessage = "已释放界面缓存；后台未运行。"
            }
            pushState()
        case "toggle_source" where page.page == .settings:
            guard let id = payload["sourceId"] as? String, discoveredApps[id] != nil,
                  let enabled = payload["enabled"] as? Bool else { return }
            if enabled { disabledSources.remove(id) } else { disabledSources.insert(id) }
            defaults.set(disabledSources.sorted(), forKey: "disabledSources")
            worker.sendCommand(["cmd": "update_config", "disabled_sources": disabledSources.sorted()])
            pushState()
        case "add_rule", "toggle_rule", "delete_rule":
            guard page.page == .settings else { return }
            updateRules(command, payload: payload)
        default:
            break // Platform-specific Windows actions are intentionally not implemented here.
        }
    }

    private func sendState(to page: SharedWebView) {
        let accent = NSColor.controlAccentColor.usingColorSpace(.sRGB)
        let rgb: [CGFloat] = accent.map { [$0.redComponent, $0.greenComponent, $0.blueComponent] } ?? [0, 0.4, 0.75]
        let hex = "#" + rgb.map { String(format: "%02X", Int((min(1, max(0, $0)) * 255).rounded())) }.joined()
        let feed = notificationFeed
        var state: [String: Any] = [
            "supportsAutoStart": true, "autoStart": LoginItem.enabled,
            "autoStartDetail": loginMessage.isEmpty ? LoginItem.detail : loginMessage,
            "supportsBalance": true, "supportsNotifications": true,
            "notifPermStatus": notificationAuthorized ? "Allowed" : "Denied",
            "notificationReadError": notificationReadError,
            "discoveredApps": discoveredApps.keys.sorted().compactMap { discoveredApps[$0] },
            "disabledSources": disabledSources.sorted(), "liveNotifs": liveNotifications,
            "recentRecords": feed,
            "recentHits": feed.prefix(12).map { row -> String in
                let matched = row["matched"] as? Bool ?? false
                let tag = matched ? "★ " : "· "
                return tag + (row["app"] as? String ?? "应用") + ": " + (row["reason"] as? String ?? "")
            },
            "running": worker.isRunning && !stopping, "stopping": stopping, "discovering": discovering,
            "usbPorts": ports, "deviceBadge": statusKind,
            "statusText": discovering && !worker.isRunning ? "正在检测 USB 圆屏…" : statusMessage,
            "paired": paired, "hasApiKey": hasApiKey, "voiceMetrics": voiceMetricsText,
            "autoModeByScreen": macMicPreference == "auto", "manualMode": manualMicMode, "effectiveMode": macMicEffective,
            "supportsMic": !macMicDevice.isEmpty || !macMicEndpoint.isEmpty,
            "micDevice": macMicDevice, "micEndpoint": macMicEndpoint, "micCapturing": macMicCapturing,
            "micDriverBundled": micDriverStatus.bundled,
            "micDriverInstalled": micDriverStatus.installed,
            "micDriverReady": micDriverStatus.loaded,
            "micProvisioning": micDriverInstalling,
            "micDriverMessage": micDriverMessage,
            "displayAwake": displayAwake, "sessionUnlocked": sessionUnlocked,
            "rules": rulePayload, "ruleVersion": ruleVersion,
            "themeMode": themeMode, "seedId": seedId, "sysAccentHex": hex,
            "sysDark": NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua,
            "supportsMemoryTrim": true, "memoryInfo": memoryInfoText()
        ]
        state.merge(balance.state) { _, current in current }
        page.send(["type": "state", "state": state])
    }

    private func pushState() {
        for page in [settingsPage, flyoutPage].compactMap({ $0 }) where loadedPages.contains(ObjectIdentifier(page)) {
            sendState(to: page)
        }
    }

    private var rulePayload: [[String: Any]] {
        (rules ?? []).map { ["id": $0.id, "text": $0.text, "enabled": $0.enabled] }
    }

    private func updateRules(_ command: String, payload: [String: Any]) {
        var updated = rules ?? []
        if command == "add_rule" {
            let text = (payload["text"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            guard !text.isEmpty, updated.count < 24 else { return }
            updated.append(RuleConfigItem(id: UUID().uuidString, text: String(text.prefix(160)), enabled: true))
        } else {
            guard let id = payload["id"] as? String, let index = updated.firstIndex(where: { $0.id == id }) else { return }
            if command == "delete_rule" {
                updated.remove(at: index)
            } else if let enabled = payload["enabled"] as? Bool {
                updated[index].enabled = enabled
            } else { return }
        }
        rules = updated
        if let data = try? JSONEncoder().encode(updated) { defaults.set(data, forKey: "rules") }
        ruleVersion += 1
        worker.sendCommand(["cmd": "update_config", "rules": rulePayload])
        pushState()
    }

    private func saveCredentials(_ payload: [String: Any]) {
        let key = (payload["apiKey"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let pairing = (payload["pairing"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        guard key.utf8.count <= 4096, pairing.utf8.count <= 16384 else {
            cloudMessage = "凭据长度超限，未保存。"
            pushState()
            return
        }
        if !key.isEmpty {
            guard KeychainStore.saveApiKey(key) else {
                cloudMessage = "钥匙串保存失败，请检查系统授权后重试。"
                pushState()
                return
            }
            hasApiKey = true
            balance.reset()
        }
        if !pairing.isEmpty { pendingPairing = pairing }
        if worker.isRunning, !stopping, !key.isEmpty || !pairing.isEmpty {
            var config: [String: Any] = ["cmd": "update_config"]
            if !key.isEmpty { config["api_key"] = key }
            if !pairing.isEmpty { config["pairing"] = pairing }
            worker.sendCommand(config)
        }
        cloudMessage = !pairing.isEmpty ? (worker.isRunning && !stopping ? "已提交配对请求。" : "配对链接仅在本次运行保留；请启动服务完成配对。")
            : !key.isEmpty ? "密钥已保存到 macOS 钥匙串。" : "未修改现有凭据。"
        pushState()
        if !key.isEmpty { balance.refresh(force: false) { key } }
    }

    private static func micEndpointName(_ value: Any?) -> String {
        guard let name = value as? String, micEndpoints.contains(name) else { return "" }
        return name
    }

    private var manualMicMode: String { macMicPreference == "sys_mic" ? "sys_mic" : "wake_word" }

    private func refreshMicDriverStatus(force: Bool = false) {
        let status = MicDriverManager.status()
        guard force || status != micDriverStatus else { return }
        micDriverStatus = status
        pushState()
    }

    private func installMicDriver() {
        guard !micDriverInstalling else { return }
        guard MicDriverManager.bundledURL != nil, MicDriverManager.installScriptURL != nil else {
            micDriverMessage = "应用包内缺少驱动或安装脚本，请重新构建 iScreen。"
            pushState()
            return
        }
        micDriverInstalling = true
        micDriverMessage = "正在请求管理员授权安装内置麦克风驱动…"
        NSApp.activate(ignoringOtherApps: true)
        pushState()
        MicDriverManager.install { [weak self] result in
            guard let self else { return }
            self.micDriverInstalling = false
            self.refreshMicDriverStatus(force: true)
            switch result {
            case .success:
                if self.micDriverStatus.installed && self.micDriverStatus.loaded {
                    self.micDriverMessage = "内置麦克风驱动已安装，Core Audio 已列出「iScreen 麦克风」。"
                } else if self.micDriverStatus.installed {
                    self.micDriverMessage = "驱动已安装，但 Core Audio 尚未列出「iScreen 麦克风」；如持续缺失，请重启电脑。"
                } else {
                    self.micDriverMessage = "驱动安装完成，但 HAL 目录中没有找到驱动；请检查系统授权。"
                }
                self.refreshDiscovery()
                self.worker.sendCommand(["cmd": "host_power", "display_awake": self.displayAwake,
                                         "session_unlocked": self.sessionUnlocked])
                DispatchQueue.main.asyncAfter(deadline: .now() + 2.0) { [weak self] in
                    guard let self else { return }
                    self.refreshMicDriverStatus(force: true)
                    self.refreshDiscovery()
                    self.worker.sendCommand(["cmd": "host_power", "display_awake": self.displayAwake,
                                             "session_unlocked": self.sessionUnlocked])
                }
            case .failure(let error):
                self.micDriverMessage = error.message
            }
            self.pushState()
        }
    }

    private func memoryInfoText() -> String {
        let host = hostMemoryMB().map { String(format: "桌面端 %.1f MB", $0) } ?? "桌面端 --"
        let workerText = worker.residentMemoryMB.map { String(format: "服务进程 %.1f MB", $0) } ?? "后台未启动"
        let iconCount = Set(appIconCache.values.map(\.key)).count
        var text = "\(host) · \(workerText) · 已缓存 \(iconCount) 个应用点阵图标"
        if !memoryMessage.isEmpty { text += " · \(memoryMessage)" }
        return text
    }

    private func refreshMemoryInfo() {
        guard settingsPage != nil else { return }
        let text = memoryInfoText()
        guard text != lastMemoryInfo else { return }
        lastMemoryInfo = text
        pushState()
    }

    private func hostMemoryMB() -> Double? {
        var info = mach_task_basic_info()
        var count = mach_msg_type_number_t(MemoryLayout<mach_task_basic_info>.size / MemoryLayout<natural_t>.size)
        let result = withUnsafeMutablePointer(to: &info) { pointer in
            pointer.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { rebound in
                task_info(mach_task_self_, task_flavor_t(MACH_TASK_BASIC_INFO), rebound, &count)
            }
        }
        guard result == KERN_SUCCESS else { return nil }
        return Double(info.resident_size) / 1048576
    }

    private func trimHostMemory() {
        URLCache.shared.removeAllCachedResponses()
        _ = malloc_zone_pressure_relief(nil, 0)
    }

    private func setMicPreference(_ mode: String) {
        guard mode == "wake_word" || !macMicDevice.isEmpty || !macMicEndpoint.isEmpty else {
            pushState()
            return
        }
        macMicPreference = mode
        defaults.set(mode, forKey: "macMicMode")
        worker.sendCommand(["cmd": "update_config", "auto_mode_by_screen": mode == "auto", "manual_mode": manualMicMode])
        pushState()
    }

    private func resetMicState() {
        macMicEffective = "wake_word"
        macMicEndpoint = ""
        macMicCapturing = false
    }

    private func startService() {
        guard !worker.isRunning, !stopping, !discovering else { return }
        // The Keychain item is WhenUnlocked; reading it while the screen is locked blocks the
        // main thread on a SecurityAgent prompt. Start without it and load it after unlock.
        let key = NotificationCenterReader.sessionInteractive
            ? KeychainStore.loadApiKey().trimmingCharacters(in: .whitespacesAndNewlines) : ""
        hasApiKey = !key.isEmpty || KeychainStore.hasApiKey()
        workerApiKeyLoaded = !key.isEmpty
        if !hasApiKey {
            cloudMessage = "未配置 DeepSeek API Key；本地麦克风直通仍可用，语音助手和云端通知暂不可用。"
            voiceMetricsText = "本地直通模式 · 未配置 DeepSeek API Key"
        } else if key.isEmpty {
            voiceMetricsText = "本地直通模式 · 解锁后加载 DeepSeek 密钥"
        } else {
            voiceMetricsText = "语音待机 · 16 kHz 单声道 PCM · DeepSeek ASR / Stella TTS"
            balance.refresh(force: false) { key }
        }
        recheckDesktopSession()
        worker.start(WorkerConfiguration(pairing: pendingPairing, api_key: key, auto_mode_by_screen: macMicPreference == "auto",
                                         manual_mode: manualMicMode, display_awake: displayAwake,
                                         session_unlocked: sessionUnlocked, rules: rules,
                                         notifications_paused: true, disabled_sources: disabledSources.sorted()))
    }

    /// Load a key deferred while locked and hand it to the already-running worker exactly once.
    private func refreshWorkerApiKey() {
        guard worker.isRunning, !workerApiKeyLoaded, !quitting,
              NotificationCenterReader.sessionInteractive else { return }
        let key = KeychainStore.loadApiKey().trimmingCharacters(in: .whitespacesAndNewlines)
        guard !key.isEmpty else { return }
        workerApiKeyLoaded = true
        hasApiKey = true
        voiceMetricsText = "语音待机 · 16 kHz 单声道 PCM · DeepSeek ASR / Stella TTS"
        worker.sendCommand(["cmd": "update_config", "api_key": key])
        balance.refresh(force: false) { key }
        pushState()
    }

    @discardableResult
    private func rememberNotifications(_ items: [NotificationCenterReader.Item]) -> Bool {
        var added = false
        for item in items {
            let content = "\(item.app_id)|\(item.app_name)|\(item.title)|\(item.body)"
            let key = (item.os_notification_id.isEmpty ? "c:" : "id:\(item.os_notification_id)|") + content
            if notificationHistory.contains(where: { $0.key == key }) { continue }
            // AX identifiers can change between scans; don't duplicate a banner still on screen.
            if notificationHistory.contains(where: {
                $0.appName == item.app_name && $0.title == item.title && $0.body == item.body
                    && abs($0.timestamp - item.timestamp) < 120
            }) { continue }
            notificationHistory.insert(StoredNotification(key: key, appID: item.app_id, appName: item.app_name,
                                                         title: item.title, subtitle: item.subtitle, body: item.body,
                                                         timestamp: item.timestamp), at: 0)
            added = true
        }
        guard added else { return false }
        if notificationHistory.count > 60 { notificationHistory.removeLast(notificationHistory.count - 60) }
        if let data = try? JSONEncoder().encode(notificationHistory) {
            defaults.set(data, forKey: "notificationHistory")
        }
        refreshLiveNotifications()
        return true
    }

    private func refreshLiveNotifications() {
        liveNotifications = notificationHistory.prefix(16).map { entry -> [String: String] in
            var row: [String: String] = ["app_name": entry.appName, "title": entry.title]
            if !entry.subtitle.isEmpty { row["subtitle"] = entry.subtitle }
            if !entry.body.isEmpty { row["body"] = entry.body }
            if let profile = iconProfile(forStored: entry) { row["iconDataUrl"] = profile.iconDataUrl }
            return row
        }
    }

    private func iconProfile(forStored entry: StoredNotification) -> AppIconProfile? {
        let key = (entry.appID.isEmpty ? entry.appName : entry.appID)
            .trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !key.isEmpty, !Self.isSystemNotificationSource(entry.appName) else { return nil }
        if let cached = appIconCache[key] { return cached }
        guard let profile = AppIconHalftone.build(appID: entry.appID, appName: entry.appName) else { return nil }
        appIconCache[key] = profile
        let nameKey = entry.appName.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if !nameKey.isEmpty, appIconCache[nameKey] == nil { appIconCache[nameKey] = profile }
        return profile
    }

    /// Worker records and locally observed banners share the existing recent-notifications feed.
    private var notificationFeed: [[String: Any]] {
        var rows = recentRecords
        var seen = Set(rows.map { "\($0["app"] as? String ?? "")|\($0["title"] as? String ?? "")" })
        for entry in notificationHistory.prefix(16) {
            let key = "\(entry.appName)|\(entry.title)"
            if seen.contains(key) { continue }
            seen.insert(key)
            var row: [String: Any] = ["app": entry.appName, "title": entry.title,
                                      "reason": entry.body.isEmpty ? "本地记录" : String(entry.body.prefix(64)),
                                      "matched": false, "local": true]
            if let profile = iconProfile(forStored: entry) { row["iconDataUrl"] = profile.iconDataUrl }
            rows.append(row)
        }
        return Array(rows.prefix(32))
    }

    private var canReadNotifications: Bool {
        notificationAuthorized && displayAwake && sessionUnlocked
            && NotificationCenterReader.sessionInteractive && !quitting
    }

    private func invalidateNotificationScan() {
        notificationEpoch += 1
        primeNotifications = true
        for index in recentRecords.indices where recentRecords[index]["delivery"] as? String == "pending" {
            recentRecords[index]["delivery"] = "cancelled"
            recentRecords[index].removeValue(forKey: "eventId")
        }
    }

    private func scanNotifications() {
        let authorized = NotificationCenterReader.authorized
        if authorized != notificationAuthorized {
            notificationAuthorized = authorized
            invalidateNotificationScan()
            if !authorized {
                notificationInteractive = false
                discoveredApps.removeAll()
                recentRecords.removeAll()
                notificationReadError = false
                worker.sendCommand(["cmd": "update_config", "notifications_paused": true])
            }
            pushState()
        }
        let readable = canReadNotifications
        if readable != notificationInteractive {
            notificationInteractive = readable
            if !readable {
                invalidateNotificationScan()
                worker.sendCommand(["cmd": "update_config", "notifications_paused": true])
                pushState()
            }
        }
        guard readable, !notificationScanInFlight else { return }
        notificationScanInFlight = true
        let epoch = notificationEpoch
        notifications.scan { [weak self] result in
            guard let self else { return }
            self.notificationScanInFlight = false
            guard epoch == self.notificationEpoch, self.canReadNotifications else { return }
            guard case let .snapshot(items) = result else {
                if !self.notificationReadError {
                    self.notificationReadError = true
                    self.invalidateNotificationScan()
                    self.worker.sendCommand(["cmd": "update_config", "notifications_paused": true])
                    self.pushState()
                }
                return
            }
            let recovered = self.notificationReadError
            self.notificationReadError = false
            // Banners are visible only briefly; persist what was actually readable so the
            // settings history survives the banner disappearing and the next app launch.
            let previousVisible = self.liveNotifications
            let historyAdded = self.rememberNotifications(items)
            var changed = recovered || historyAdded || self.liveNotifications != previousVisible
            for item in items {
                let key = (item.app_id.isEmpty ? item.app_name : item.app_id)
                    .trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
                guard !key.isEmpty else { continue }
                if self.discoveredApps[key] == nil, self.discoveredApps.count >= 100 { continue }
                var app = self.discoveredApps[key] ?? ["key": key, "appName": item.app_name]
                app["appName"] = item.app_name
                if let profile = self.iconProfile(for: item) {
                    app["iconDataUrl"] = profile.iconDataUrl
                    app["accentHex"] = profile.accentHex
                }
                if self.discoveredApps[key] != app {
                    changed = true
                }
                self.discoveredApps[key] = app
            }
            let transient = Array(items.filter(\.isTransient).prefix(16))
            if self.worker.isRunning, !self.stopping, !self.connectedPort.isEmpty,
               let data = try? JSONEncoder().encode(transient),
               let snapshot = try? JSONSerialization.jsonObject(with: data) {
                if self.primeNotifications {
                    self.worker.sendCommand(["cmd": "update_config", "notifications_paused": false])
                }
                var command: [String: Any] = ["cmd": "notifications_snapshot", "items": snapshot,
                                              "prime": self.primeNotifications]
                let icons = self.pendingAppIcons(for: items)
                if !icons.isEmpty { command["app_icons"] = icons }
                self.worker.sendCommand(command)
                self.primeNotifications = false
            }
            if changed { self.pushState() }
        }
    }

    /// System Settings grants Accessibility to the running process only after it is recreated.
    /// A short-lived copy of the same binary reports the fresh TCC state; then relaunch once.
    private func watchNotificationPermission() {
        guard !NotificationCenterReader.authorized else { return }
        notificationPermissionDeadline = Date().addingTimeInterval(180)
        notificationPermissionWatch?.invalidate()
        notificationPermissionWatch = Timer.scheduledTimer(withTimeInterval: 1.5, repeats: true) { [weak self] timer in
            guard let self else { timer.invalidate(); return }
            guard !self.quitting, Date() < self.notificationPermissionDeadline else {
                timer.invalidate()
                self.notificationPermissionWatch = nil
                return
            }
            self.checkNotificationPermission()
        }
    }

    private func checkNotificationPermission() {
        guard !notificationPermissionChecking, !quitting, let executable = Bundle.main.executableURL else { return }
        notificationPermissionChecking = true
        let probe = Process()
        probe.executableURL = executable
        probe.arguments = ["--accessibility-check"]
        probe.standardOutput = FileHandle.nullDevice
        probe.standardError = FileHandle.nullDevice
        probe.terminationHandler = { [weak self] child in
            DispatchQueue.main.async {
                guard let self else { return }
                self.notificationPermissionChecking = false
                guard child.terminationStatus == 0, !self.quitting else { return }
                self.notificationPermissionWatch?.invalidate()
                self.notificationPermissionWatch = nil
                self.relaunchForNotificationPermission()
            }
        }
        do {
            try probe.run()
        } catch {
            notificationPermissionChecking = false
        }
    }

    private func relaunchForNotificationPermission() {
        guard !quitting else { return }
        let path = Bundle.main.bundlePath
        let quoted = "'" + path.replacingOccurrences(of: "'", with: "'\\''") + "'"
        let settings = settingsWindow?.isVisible == true
        let wasRunning = worker.isRunning
        // Wait for this instance (and its USB worker) to exit before opening the fresh one.
        var arguments: [String] = []
        if settings { arguments.append("--settings") }
        if wasRunning { arguments.append("--start-service") }
        let args = arguments.isEmpty ? "" : " --args " + arguments.joined(separator: " ")
        let command = "sleep 8; /usr/bin/open -n -a \(quoted)" + args
        let launcher = Process()
        launcher.executableURL = URL(fileURLWithPath: "/bin/sh")
        launcher.arguments = ["-c", command]
        launcher.standardOutput = FileHandle.nullDevice
        launcher.standardError = FileHandle.nullDevice
        try? launcher.run()
        quitting = true
        worker.stop()
        NSApp.terminate(nil)
    }

    private func iconProfile(for item: NotificationCenterReader.Item) -> AppIconProfile? {
        let key = (item.app_id.isEmpty ? item.app_name : item.app_id)
            .trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !key.isEmpty, !Self.isSystemNotificationSource(item.app_name) else { return nil }
        if let cached = appIconCache[key] { return cached }
        guard let profile = AppIconHalftone.build(appID: item.app_id, appName: item.app_name) else { return nil }
        appIconCache[key] = profile
        let nameKey = item.app_name.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if !nameKey.isEmpty, appIconCache[nameKey] == nil { appIconCache[nameKey] = profile }
        return profile
    }

    private func iconProfile(appName: String) -> AppIconProfile? {
        let name = appName.trimmingCharacters(in: .whitespacesAndNewlines)
        let key = name.lowercased()
        guard !key.isEmpty, !Self.isSystemNotificationSource(name) else { return nil }
        if let cached = appIconCache[key] { return cached }
        guard let profile = AppIconHalftone.build(appID: "", appName: name) else { return nil }
        appIconCache[key] = profile
        return profile
    }

    private static func isSystemNotificationSource(_ name: String) -> Bool {
        name == "通知中心" || name == "Notification Center"
    }

    /// Build each app icon once per worker session; the worker keys cards by bundle id or display name.
    private func pendingAppIcons(for items: [NotificationCenterReader.Item]) -> [String: Any] {
        var icons: [String: Any] = [:]
        for item in items {
            let key = (item.app_id.isEmpty ? item.app_name : item.app_id)
                .trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            guard !key.isEmpty, !appIconsSent.contains(key) else { continue }
            guard let profile = iconProfile(for: item) else { continue }
            appIconsSent.insert(key)
            let payload: [String: Any] = ["mask_b64": profile.maskB64,
                                          "accent_rgb565": Int(profile.accentRgb565)]
            icons[key] = payload
            let nameKey = item.app_name.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            if !nameKey.isEmpty { icons[nameKey] = payload }
        }
        return icons
    }

    private func setStatus(_ kind: String, _ message: String) {
        statusKind = kind
        statusMessage = message
        statusItem.button?.toolTip = "iScreen — \(message)"
        pushState()
    }

    private func updateWorkerStatus(_ state: String, text: String) {
        switch state {
        case "waiting":
            if !connectedPort.isEmpty {
                invalidateNotificationScan()
                worker.sendCommand(["cmd": "update_config", "notifications_paused": true])
            }
            connectedPort = ""
            resetMicState()
            setStatus("waiting", text)
        case "ready":
            break // The structured ready event supplies the actual connected port.
        case "stopped":
            voiceMetricsText = "语音待机 · 16 kHz 单声道 PCM · DeepSeek ASR / Stella TTS"
            setStatus("idle", text)
        case "memory-trimmed":
            memoryMessage = text + "；系统不一定立即回收驻留内存。"
            pushState()
        case "connecting", "voice-error":
            cloudMessage = text
            voiceMetricsText = text
            pushState()
        case "recognizing", "thinking", "speaking", "reply":
            voiceMetricsText = text
            setStatus(state, text)
        case "mic-status", "mode-switched", "config-updated", "scan-record", "card-pushed", "card-ack", "rule-skip":
            break
        default:
            setStatus(state, text)
        }
    }

    private func updateWorkerEvent(_ state: String, fields: [String: Any]) {
        if state == "mode-switched" || state == "ready" {
            if let mode = fields["effective_mode"] as? String, ["sys_mic", "wake_word"].contains(mode) {
                macMicEffective = mode
            }
            if let mic = fields["mic"] as? [String: Any] {
                macMicEndpoint = Self.micEndpointName(mic["endpoint"])
                macMicCapturing = mic["capturing"] as? Bool == true && !macMicEndpoint.isEmpty
            }
            if state == "mode-switched" { pushState() }
        }
        if state == "ready", let port = fields["port"] as? String {
            connectedPort = port
            if !ports.contains(port) { ports.append(port) }
            if let saved = fields["paired"] as? Bool { paired = saved }
            setStatus("ready", "圆屏 USB 已连接（\(port)）")
            scanNotifications()
        } else if state == "scan-record", canReadNotifications,
                  let record = fields["record"] as? [String: Any] {
            let appName = record["app"] as? String ?? "应用"
            var row: [String: Any] = ["app": appName,
                                      "title": record["title"] as? String ?? "",
                                      "reason": record["reason"] as? String ?? "",
                                      "matched": record["matched"] as? Bool ?? false]
            if let profile = iconProfile(appName: appName) {
                row["iconDataUrl"] = profile.iconDataUrl
            }
            if let event = record["event_id"] as? Int {
                row["eventId"] = event
                row["delivery"] = "pending"
            }
            recentRecords.insert(row, at: 0)
            recentRecords = Array(recentRecords.prefix(24))
            pushState()
        } else if state == "card-ack", let event = fields["event_id"] as? Int, let ack = fields["ack"] as? String,
                  let index = recentRecords.firstIndex(where: { $0["eventId"] as? Int == event }) {
            if ack == "displayed" {
                recentRecords[index]["delivery"] = "displayed"
            } else if ack == "dropped" || ack == "dismissed" {
                if recentRecords[index]["delivery"] as? String != "displayed" {
                    recentRecords[index]["delivery"] = "dropped"
                }
            }
            pushState()
        } else if state == "paired" {
            paired = true
            pendingPairing = ""
            cloudMessage = "BaoCode 已配对。"
            voiceMetricsText = "BaoCode 已配对。"
            pushState()
        } else if state == "error" {
            cloudMessage = statusMessage
            voiceMetricsText = statusMessage
            pushState()
        }
    }

    private func observeDesktop() {
        let ws = NSWorkspace.shared.notificationCenter
        ws.addObserver(forName: NSWorkspace.sessionDidResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
            self?.sessionUnlocked = false
            self?.sendHostPower()
        }
        ws.addObserver(forName: NSWorkspace.sessionDidBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
            // The notification reader also checks the current console and lock state.
            self?.sessionUnlocked = true
            self?.sendHostPower()
        }
        ws.addObserver(forName: NSWorkspace.screensDidSleepNotification, object: nil, queue: .main) { [weak self] _ in
            self?.displayAwake = false
            self?.sendHostPower()
        }
        ws.addObserver(forName: NSWorkspace.screensDidWakeNotification, object: nil, queue: .main) { [weak self] _ in
            self?.displayAwake = true
            self?.sendHostPower()
        }
        let center = DistributedNotificationCenter.default()
        center.addObserver(forName: NSNotification.Name("com.apple.screenIsLocked"), object: nil, queue: .main) { [weak self] _ in
            self?.sessionUnlocked = false
            self?.sendHostPower()
        }
        center.addObserver(forName: NSNotification.Name("com.apple.screenIsUnlocked"), object: nil, queue: .main) { [weak self] _ in
            self?.sessionUnlocked = true
            self?.sendHostPower()
        }
        center.addObserver(forName: NSNotification.Name("AppleInterfaceThemeChangedNotification"), object: nil, queue: .main) { [weak self] _ in
            self?.pushState()
        }
        // tccd posts this when Accessibility changes. The running process may keep its old
        // answer, so re-check briefly and otherwise restart to pick up a fresh TCC cache.
        center.addObserver(forName: NSNotification.Name("com.apple.accessibility.api"), object: nil, queue: .main) { [weak self] _ in
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) {
                guard let self, !self.quitting else { return }
                if NotificationCenterReader.authorized {
                    self.notificationPermissionWatch?.invalidate()
                    self.notificationPermissionWatch = nil
                    self.scanNotifications()
                    self.pushState()
                } else if self.notificationPermissionWatch != nil {
                    self.notificationPermissionWatch?.invalidate()
                    self.notificationPermissionWatch = nil
                    self.relaunchForNotificationPermission()
                }
            }
        }
    }

    private func recheckDesktopSession() {
        let awake = CGDisplayIsAsleep(CGMainDisplayID()) == 0
        let unlocked = NotificationCenterReader.sessionInteractive
        guard awake != displayAwake || unlocked != sessionUnlocked else { return }
        displayAwake = awake
        sessionUnlocked = unlocked
        sendHostPower()
    }

    private func sendHostPower() {
        invalidateNotificationScan()
        worker.sendCommand(["cmd": "host_power", "display_awake": displayAwake, "session_unlocked": sessionUnlocked])
        worker.sendCommand(["cmd": "update_config", "notifications_paused": true])
        scanNotifications()
        refreshWorkerApiKey()
        pushState()
    }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard worker.isRunning else { return .terminateNow }
        quitting = true
        worker.stop()
        return .terminateLater
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }
}

@main
struct IScreenApp {
    static func main() {
        let app = NSApplication.shared
        let delegate = AppDelegate()
        app.delegate = delegate
        withExtendedLifetime(delegate) { app.run() }
    }
}
