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
    private var pairingLoaded = false
    private var startAfterDiscovery = false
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
    private var notificationPermissionCheckStarted = Date.distantPast
    private var notificationPermissionNeedsRestart = false
    private var restartInProgress = false
    private var restartHelper: Process?
    private var restartMessage = ""
    private var permissionDialogVisible = false
    private var waitingForPermissionReturn = false
    private var notificationStatusReplies: [String: ([String: Any]) -> Void] = [:]
    private var primeNotifications = true
    private var hasNotificationListBaseline = false
    private var disabledSources = Set<String>()
    private var discoveredApps: [String: [String: String]] = [:]
    private var liveNotifications: [[String: String]] = []
    private var notificationHistory: [StoredNotification] = []
    private var recentRecords: [[String: Any]] = []
    private var appIconCache: [String: AppIconProfile] = [:]
    private var appIconsSent = Set<String>()
    private var quitting = false
    private var sessionUnlocked = NotificationCenterReader.sessionInteractive
    private var macMicPreference = "auto"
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
        if ProcessInfo.processInfo.arguments.contains("--running-notification-status") || ProcessInfo.processInfo.arguments.contains("--notification-test") {
            print(AppNotificationStatus.queryRunningApp(test: ProcessInfo.processInfo.arguments.contains("--notification-test")) ?? "runningApp=unresponsive")
            fflush(stdout)
            exit(0)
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
            let reader = NotificationCenterReader()
            reader.scan(includeContents: false) { result in
                switch result {
                case .denied: report += " result=denied"
                case .unavailable: report += " result=unavailable"
                case .snapshot(let items):
                    report += " result=snapshot items=\(items.count)"
                    report += " list=\(items.filter { !$0.isTransient }.count) transient=\(items.filter(\.isTransient).count)"
                }
                report += " windows=\(reader.stats.windows) visited=\(reader.stats.visited) cards=\(reader.stats.cards) limited=\(reader.stats.limited)"
                done = true
            }
            let deadline = Date().addingTimeInterval(4)
            while !done && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.05))
            }
            let output = report + (done ? "" : " result=timeout")
            print(output)
            fflush(stdout)
            exit(done ? 0 : 1)
        }
        NSApp.setActivationPolicy(.accessory)
        themeMode = defaults.string(forKey: "themeMode") ?? "system"
        seedId = defaults.string(forKey: "seedId") ?? "system"
        if let savedMode = defaults.string(forKey: "macMicMode"), ["auto", "sys_mic", "wake_word"].contains(savedMode) {
            macMicPreference = savedMode
        }
        if defaults.string(forKey: "macMicMode") == nil {
            defaults.set(macMicPreference, forKey: "macMicMode")
        }
        // WhenUnlocked secrets are loaded only after the desktop session is interactive.
        loadPendingPairing()
        if let saved = defaults.data(forKey: "rules") {
            rules = try? JSONDecoder().decode([RuleConfigItem].self, from: saved)
        }
        hasApiKey = KeychainStore.hasApiKey()
        notificationAuthorized = NotificationCenterReader.authorized
        disabledSources = Set((defaults.stringArray(forKey: "disabledSources") ?? []).map {
            NotificationCenterReader.canonicalApplicationID($0).lowercased()
        }.filter { !$0.isEmpty })
        defaults.set(disabledSources.sorted(), forKey: "disabledSources")
        if let data = defaults.data(forKey: "notificationHistory"),
           let stored = try? JSONDecoder().decode([StoredNotification].self, from: data) {
            notificationHistory = stored.map { entry in
                let id = NotificationCenterReader.canonicalApplicationID(entry.appID)
                guard id != entry.appID else { return entry }
                let name = NotificationCenterReader.applicationName(for: id)
                // Preserve notification identity/content while repairing only the source.
                var fields = Data(base64Encoded: entry.key).flatMap { try? JSONDecoder().decode([String].self, from: $0) }
                if fields?.count == 5 {
                    fields?[1] = id
                    fields?[2] = name
                }
                let key = fields.flatMap { try? JSONEncoder().encode($0) }?.base64EncodedString() ?? entry.key
                return StoredNotification(key: key, appID: id, appName: name, title: entry.title,
                                          subtitle: entry.subtitle, body: entry.body, timestamp: entry.timestamp)
            }
            if let data = try? JSONEncoder().encode(notificationHistory) { defaults.set(data, forKey: "notificationHistory") }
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
        // Accessibility exposes transient banners only while visible; poll more often than
        // the shortest normal banner lifetime while keeping scans serialized below.
        Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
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
            guard let self, self.quitting else { return }
            if self.restartInProgress {
                // Drain the worker before asking AppKit to quit. Do not enter its
                // terminateLater nested loop during a WebKit callback.
                DispatchQueue.main.async { NSApp.terminate(nil) }
            } else {
                NSApp.reply(toApplicationShouldTerminate: true)
            }
        }
        let arguments = ProcessInfo.processInfo.arguments
        // --settings controls the initial window, not whether the background service runs.
        // The packaged launcher opens settings with this flag, so skipping startService here
        // leaves USB, notification forwarding, and the worker stopped on every normal launch.
        startService()
        if arguments.contains("--settings") {
            openSettings()
        }
    }

    func applicationDidBecomeActive(_ notification: Notification) {
        checkNotificationPermission()
        if waitingForPermissionReturn {
            waitingForPermissionReturn = false
            DispatchQueue.main.async { [weak self] in self?.restartForNotificationPermission() }
        }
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
            // Keep the shared custom titlebar and let the native traffic lights
            // float over it, matching the original cross-platform appearance.
            win.title = "iScreen"
            win.titleVisibility = .hidden
            win.titlebarAppearsTransparent = true
            win.isMovableByWindowBackground = true
            // The shared HTML titlebar owns the aligned traffic-light controls.
            // Keep AppKit's buttons hidden so it cannot relayout a second group.
            for kind in [NSWindow.ButtonType.closeButton, .miniaturizeButton, .zoomButton] {
                win.standardWindowButton(kind)?.isHidden = true
            }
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
            defer {
                if self.startAfterDiscovery {
                    self.startAfterDiscovery = false
                    self.startService()
                }
            }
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
        case "window_min" where page.page == .settings:
            settingsWindow?.miniaturize(nil)
        case "window_max" where page.page == .settings:
            if let window = settingsWindow {
                if window.isZoomed { window.zoom(nil) } else { window.zoom(nil) }
            }
        case "window_close" where page.page == .settings:
            settingsWindow?.performClose(nil)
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
            showNotificationPermissionDialog()
        case "restart_for_notif_perm" where page.page == .settings:
            restartForNotificationPermission()
        case "scan_notifs" where page.page == .settings:
            scanNotifications(showFeedback: true)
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
            "notifPermStatus": notificationAuthorized ? "Allowed" : (notificationPermissionWatch != nil ? "Pending" : "NotGranted"),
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
            "cloudMessage": cloudMessage,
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
            workerApiKeyLoaded = worker.isRunning && !stopping
            balance.reset()
        }
        if !pairing.isEmpty {
            guard KeychainStore.savePairing(pairing) else {
                cloudMessage = "配对链接保存失败，请检查钥匙串授权后重试。"
                pushState()
                return
            }
            pendingPairing = pairing
            pairingLoaded = true
        }
        if worker.isRunning, !stopping, !key.isEmpty || !pairing.isEmpty {
            var config: [String: Any] = ["cmd": "update_config"]
            if !key.isEmpty { config["api_key"] = key }
            if !pairing.isEmpty { config["pairing"] = pairing }
            worker.sendCommand(config)
        }
        cloudMessage = !pairing.isEmpty ? (worker.isRunning && !stopping ? "已提交配对请求，请在 BaoCode 确认。" : "配对链接已安全保存到钥匙串，正在启动服务完成配对。")
            : !key.isEmpty ? "密钥已保存到 macOS 钥匙串。" : "未修改现有凭据。"
        pushState()
        if !pairing.isEmpty, !worker.isRunning, !stopping {
            startService()
        }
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

    private func loadPendingPairing() {
        guard !pairingLoaded, NotificationCenterReader.sessionInteractive else { return }
        pairingLoaded = true
        pendingPairing = KeychainStore.loadPairing()
        if worker.isRunning, !stopping, !pendingPairing.isEmpty {
            worker.sendCommand(["cmd": "update_config", "pairing": pendingPairing])
        }
    }

    private func startService() {
        guard !worker.isRunning, !stopping, !quitting, !restartInProgress else { return }
        if discovering {
            startAfterDiscovery = true
            return
        }
        loadPendingPairing()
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
        loadPendingPairing()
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
            // JSON escaping prevents delimiters in app text from creating key collisions.
            let fields = [item.os_notification_id, item.app_id, item.app_name, item.title, item.body]
            let keyData = try? JSONEncoder().encode(fields)
            let key = (keyData ?? Data()).base64EncodedString()
            let legacyContent = "\(item.app_id)|\(item.app_name)|\(item.title)|\(item.body)"
            let legacyKey = (item.os_notification_id.isEmpty ? "c:" : "id:\(item.os_notification_id)|") + legacyContent
            if notificationHistory.contains(where: { $0.key == key || $0.key == legacyKey }) { continue }
            // If AX exposes a stable ID, allow repeated notifications with identical text.
            // Only content-only cards need the conservative fallback deduplication.
            if item.os_notification_id.isEmpty,
               notificationHistory.contains(where: {
                   $0.appName == item.app_name && $0.title == item.title && $0.body == item.body
               }) { continue }
            notificationHistory.append(StoredNotification(key: key, appID: item.app_id, appName: item.app_name,
                                                           title: item.title, subtitle: item.subtitle, body: item.body,
                                                           timestamp: item.timestamp))
            notificationHistory.sort { $0.timestamp > $1.timestamp }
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
        iconProfile(appID: entry.appID, appName: entry.appName)
    }

    /// Worker records and locally observed banners share the existing recent-notifications feed.
    private var notificationFeed: [[String: Any]] {
        var rows = recentRecords
        var seen = Set(rows.map {
            "\($0["app"] as? String ?? "")|\($0["title"] as? String ?? "")|\($0["reason"] as? String ?? "")|\($0["local"] as? Bool ?? false)"
        })
        for entry in notificationHistory.prefix(16) {
            let key = "\(entry.appName)|\(entry.title)|\(entry.body)|true"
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
        hasNotificationListBaseline = false
        for index in recentRecords.indices where recentRecords[index]["delivery"] as? String == "pending" {
            recentRecords[index]["delivery"] = "cancelled"
            recentRecords[index].removeValue(forKey: "eventId")
        }
    }

    private func notificationScanFeedback(_ message: String) {
        let alert = NSAlert()
        alert.messageText = "通知扫描结果"
        alert.informativeText = message
        alert.addButton(withTitle: "好")
        if let window = settingsWindow { alert.beginSheetModal(for: window) }
    }

    private func scanNotifications(showFeedback: Bool = false) {
        let authorized = NotificationCenterReader.authorized
        if authorized && (notificationPermissionWatch != nil || notificationPermissionNeedsRestart) {
            notificationPermissionWatch?.invalidate()
            notificationPermissionWatch = nil
            notificationPermissionNeedsRestart = false
        }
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
        guard readable, !notificationScanInFlight else {
            if showFeedback {
                notificationScanFeedback(!authorized ? "请先授予辅助功能权限。"
                    : !readable ? "屏幕休眠或锁定时暂停读取；解锁后请重试。" : "正在扫描，请稍后重试。")
            }
            return
        }
        notificationScanInFlight = true
        let epoch = notificationEpoch
        notifications.scan { [weak self] result in
            guard let self else { return }
            self.notificationScanInFlight = false
            guard epoch == self.notificationEpoch, self.canReadNotifications else { return }
            guard case let .snapshot(items) = result else {
                if showFeedback { self.notificationScanFeedback("当前无法读取通知中心。请确认辅助功能授权，打开通知中心后重试。") }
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
            // Do not commit snapshots until worker, USB, and the Keychain key are ready.
            // Otherwise a blocked notification is consumed as a duplicate before it can be
            // evaluated after the forwarding gate opens.
            if self.worker.isRunning, !self.stopping, !self.connectedPort.isEmpty,
               self.hasApiKey, self.workerApiKeyLoaded {
                if self.primeNotifications {
                    self.worker.sendCommand(["cmd": "update_config", "notifications_paused": false])
                }
                let icons = self.pendingAppIcons(for: items)
                let hasList = items.contains { !$0.isTransient }
                var sentSnapshot = false
                for batch in NotificationCenterReader.forwardingSnapshots(items, prime: self.primeNotifications,
                                                                          primeList: hasList && !self.hasNotificationListBaseline) {
                    guard let data = try? JSONEncoder().encode(batch.items),
                          let snapshot = try? JSONSerialization.jsonObject(with: data) else { continue }
                    var command: [String: Any] = ["cmd": "notifications_snapshot", "items": snapshot,
                                                  "prime": batch.prime]
                    if !icons.isEmpty { command["app_icons"] = icons }
                    self.worker.sendCommand(command)
                    sentSnapshot = true
                }
                if sentSnapshot {
                    self.primeNotifications = false
                    if hasList { self.hasNotificationListBaseline = true }
                }
            }
            if changed { self.pushState() }
            if showFeedback {
                var message = "本次读到 \(items.count) 条通知（列表 \(items.filter { !$0.isTransient }.count)，横幅 \(items.filter(\.isTransient).count)）。"
                if items.isEmpty { message += "\n辅助功能已授权，但当前没有可读取的通知卡片；macOS 不保证在通知中心关闭时暴露历史列表。请打开通知中心后重试。" }
                if !self.worker.isRunning || self.stopping { message += "\n后台未运行，当前仅本地预览。" }
                else if self.connectedPort.isEmpty { message += "\n圆屏未连接，暂不进行云端筛选或发送提醒。" }
                else if !self.hasApiKey { message += "\n未配置 DeepSeek 密钥，暂不进行云端筛选。" }
                else { message += "\n历史列表仅建立去重基线；之后新读到的通知才参与云端筛选。" }
                self.notificationScanFeedback(message)
            }
        }
    }

    /// Poll only this process, for a bounded interval. An ambiguous TCC event is not a grant
    /// and never causes a restart. A manual restart remains available if trust stays stale.
    private func watchNotificationPermission() {
        guard !NotificationCenterReader.authorized, notificationPermissionWatch == nil else { return }
        notificationPermissionCheckStarted = Date()
        notificationPermissionDeadline = Date().addingTimeInterval(180)
        notificationPermissionNeedsRestart = false
        notificationPermissionWatch = Timer.scheduledTimer(withTimeInterval: 1.5, repeats: true) { [weak self] timer in
            guard let self, !self.quitting else { timer.invalidate(); return }
            self.checkNotificationPermission()
        }
        pushState()
    }

    private func checkNotificationPermission() {
        guard !quitting else { return }
        if NotificationCenterReader.authorized {
            notificationPermissionWatch?.invalidate()
            notificationPermissionWatch = nil
            notificationPermissionNeedsRestart = false
        } else if notificationPermissionWatch != nil {
            // This means only "not confirmed in this process", not "the user denied it".
            notificationPermissionNeedsRestart = Date().timeIntervalSince(notificationPermissionCheckStarted) >= 8
            if Date() >= notificationPermissionDeadline {
                notificationPermissionWatch?.invalidate()
                notificationPermissionWatch = nil
            }
        }
        scanNotifications()
        pushState()
    }

    private func confirmSyntheticNotificationTest() {
        guard !quitting, worker.isRunning, settingsWindow?.attachedSheet == nil else { return }
        let alert = NSAlert()
        alert.messageText = "测试通知筛选与圆屏提醒"
        alert.informativeText = "仅发送一条固定内容“测试构建已完成”给 DeepSeek，按当前规则选择模板并发送到圆屏。会产生一次 API 用量，不重放历史通知。"
        alert.addButton(withTitle: "发送测试")
        alert.addButton(withTitle: "取消")
        if let window = settingsWindow {
            alert.beginSheetModal(for: window) { [weak self] response in
                if response == .alertFirstButtonReturn { self?.worker.sendCommand(["cmd": "notification_test"]) }
            }
        }
    }

    private func showNotificationPermissionDialog() {
        guard !quitting, !restartInProgress, !permissionDialogVisible else { return }
        permissionDialogVisible = true
        let alert = NSAlert()
        alert.messageText = "通知读取权限"
        alert.informativeText = "请在系统设置 → 隐私与安全性 → 辅助功能中允许 iScreen。若已经授权，可重启应用使权限生效。\n\n当前应用：\(Bundle.main.bundlePath)"
        alert.addButton(withTitle: "打开系统设置")
        alert.addButton(withTitle: "已授权，重启")
        alert.addButton(withTitle: "取消")
        let finish: (NSApplication.ModalResponse) -> Void = { [weak self] response in
            guard let self else { return }
            self.permissionDialogVisible = false
            if response == .alertFirstButtonReturn {
                self.waitingForPermissionReturn = true
                self.watchNotificationPermission()
                NotificationCenterReader.requestPermission()
            } else if response == .alertSecondButtonReturn {
                DispatchQueue.main.async { self.restartForNotificationPermission() }
            }
        }
        if let window = settingsWindow {
            alert.beginSheetModal(for: window, completionHandler: finish)
        } else { finish(alert.runModal()) }
    }

    private func restartForNotificationPermission() {
        guard !quitting, !restartInProgress, !permissionDialogVisible else { return }
        permissionDialogVisible = true
        let alert = NSAlert()
        alert.messageText = "需要重启 iScreen"
        alert.informativeText = "macOS 辅助功能权限需要在应用重新启动后生效。现在关闭并重新打开 iScreen 吗？"
        alert.addButton(withTitle: "重启应用")
        alert.addButton(withTitle: "取消")
        let finish: (NSApplication.ModalResponse) -> Void = { [weak self] response in
            guard let self else { return }
            self.permissionDialogVisible = false
            guard response == .alertFirstButtonReturn else { return }
            DispatchQueue.main.async { self.beginRestartForNotificationPermission() }
        }
        if let window = settingsWindow {
            alert.beginSheetModal(for: window, completionHandler: finish)
        } else {
            finish(alert.runModal())
        }
    }

    private func beginRestartForNotificationPermission() {
        guard !quitting, !restartInProgress else { return }
        restartInProgress = true
        restartMessage = "正在准备安全重启…"
        pushState()
        // Always restore settings; start the worker only if it was running before restart.
        AppRelaunch.prepare(startService: worker.isRunning && !stopping) { [weak self] helper in
            guard let self else { helper?.terminate(); return }
            guard let helper, !self.quitting else {
                helper?.terminate()
                self.restartInProgress = false
                self.restartMessage = "无法准备安全重启，未关闭当前应用。请稍后重试。"
                self.pushState()
                self.notificationScanFeedback(self.restartMessage)
                return
            }
            self.restartHelper = helper
            self.notificationPermissionWatch?.invalidate()
            self.notificationPermissionWatch = nil
            self.quitting = true
            self.popover.performClose(nil)
            if self.worker.isRunning {
                self.worker.stop()
            } else {
                DispatchQueue.main.async { NSApp.terminate(nil) }
            }
        }
    }

    private func iconProfile(for item: NotificationCenterReader.Item) -> AppIconProfile? {
        iconProfile(appID: item.app_id, appName: item.app_name)
    }

    private func iconProfile(appName: String) -> AppIconProfile? {
        iconProfile(appID: "", appName: appName.trimmingCharacters(in: .whitespacesAndNewlines))
    }

    private func iconProfile(appID: String, appName: String) -> AppIconProfile? {
        let key = (appID.isEmpty ? appName : appID)
            .trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !key.isEmpty, !Self.isSystemNotificationSource(appName) else { return nil }
        if let cached = appIconCache[key] { return cached }
        guard let profile = AppIconHalftone.build(appID: appID, appName: appName) else { return nil }
        appIconCache[key] = profile
        let nameKey = appName.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if !nameKey.isEmpty, appIconCache[nameKey] == nil { appIconCache[nameKey] = profile }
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
        case "mic-status", "mode-switched", "config-updated", "scan-record", "card-pushed", "card-ack", "rule-skip", "notification-status":
            break
        default:
            setStatus(state, text)
        }
    }

    private func updateWorkerEvent(_ state: String, fields: [String: Any]) {
        if state == "notification-status", let id = fields["request_id"] as? String {
            notificationStatusReplies.removeValue(forKey: id)?(fields)
            return
        }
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
            } else if ack == "dropped" || ack == "dismissed" || ack == "expired" {
                if recentRecords[index]["delivery"] as? String != "displayed" {
                    recentRecords[index]["delivery"] = "dropped"
                }
            }
            pushState()
        } else if state == "paired" {
            paired = true
            pendingPairing = ""
            _ = KeychainStore.clearPairing()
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
            // Session activity is not the same as an unlocked screen. Re-read the
            // authoritative console/lock state instead of asserting either value.
            self?.recheckDesktopSession()
        }
        ws.addObserver(forName: NSWorkspace.sessionDidBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
            // A login session can be active while its password screen is still locked.
            self?.recheckDesktopSession()
        }
        ws.addObserver(forName: NSWorkspace.screensDidSleepNotification, object: nil, queue: .main) { [weak self] _ in
            self?.recheckDesktopSession()
        }
        ws.addObserver(forName: NSWorkspace.screensDidWakeNotification, object: nil, queue: .main) { [weak self] _ in
            self?.recheckDesktopSession()
        }
        let center = DistributedNotificationCenter.default()
        center.addObserver(forName: AppNotificationStatus.request, object: AppInstanceLock.userObject, queue: .main) { [weak self] event in
            guard let self, let id = event.userInfo?["requestID"] as? String else { return }
            if event.userInfo?["test"] as? Bool == true {
                self.confirmSyntheticNotificationTest()
            }
            let reader = NotificationCenterReader()
            reader.scan(includeContents: false) { result in
                let outcome: String
                switch result {
                case .denied: outcome = "denied"
                case .unavailable: outcome = "unavailable"
                case .snapshot(let items): outcome = "snapshot cards=\(items.count)"
                }
                let report = "pid=\(getpid()) trusted=\(NotificationCenterReader.authorized) uiAuthorized=\(self.notificationAuthorized) interactive=\(NotificationCenterReader.sessionInteractive) result=\(outcome) windows=\(reader.stats.windows)"
                let publish: (String) -> Void = { suffix in
                    center.postNotificationName(AppNotificationStatus.reply, object: id,
                                                userInfo: ["report": report + suffix], deliverImmediately: true)
                }
                guard self.worker.isRunning else { publish(" worker=stopped"); return }
                self.notificationStatusReplies[id] = { fields in
                    let keys = ["usb_ready", "has_key", "paused", "forwarding", "caps", "proto", "queue_length", "evaluating"]
                    publish(" worker=running " + keys.map { "\($0)=\(fields[$0] ?? "unknown")" }.joined(separator: " "))
                }
                self.worker.sendCommand(["cmd": "notification_status", "request_id": id])
                DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
                    if self.notificationStatusReplies.removeValue(forKey: id) != nil { publish(" worker=unresponsive") }
                }
            }
        }
        center.addObserver(forName: NSNotification.Name("com.apple.screenIsLocked"), object: nil, queue: .main) { [weak self] _ in
            self?.recheckDesktopSession()
        }
        center.addObserver(forName: NSNotification.Name("com.apple.screenIsUnlocked"), object: nil, queue: .main) { [weak self] _ in
            self?.recheckDesktopSession()
        }
        center.addObserver(forName: NSNotification.Name("AppleInterfaceThemeChangedNotification"), object: nil, queue: .main) { [weak self] _ in
            self?.pushState()
        }
        center.addObserver(forName: AppInstanceLock.activation, object: AppInstanceLock.userObject, queue: .main) { [weak self] _ in
            guard let self, !self.quitting else { return }
            self.openSettings()
        }
        // Events can describe a grant, revocation, or an unrelated process. Check locally only.
        center.addObserver(forName: NSNotification.Name("com.apple.accessibility.api"), object: nil, queue: .main) { [weak self] _ in
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) {
                self?.checkNotificationPermission()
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
        let arguments = CommandLine.arguments
        if arguments.contains("--relaunch-after") {
            exit(AppRelaunch.run(arguments: arguments))
        }
        // Diagnostics never create windows/workers and deliberately bypass the GUI lock.
        let diagnostic = arguments.contains("--driver-status") || arguments.contains("--notification-status")
            || arguments.contains("--running-notification-status") || arguments.contains("--notification-test")
        var instance: AppInstanceLock?
        if !diagnostic {
            do {
                let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
                let lock = try AppInstanceLock(directory: support.appendingPathComponent("iScreen", isDirectory: true))
                guard lock.acquired else { AppInstanceLock.activateExisting(); return }
                instance = lock
                // Older builds do not own a lock. Activate them rather than start a second
                // USB worker or terminate an old copy without the user's consent.
                let ownLaunch = NSRunningApplication.current.launchDate ?? Date()
                if NSRunningApplication.runningApplications(withBundleIdentifier: "dev.iscreen.desktop").contains(where: {
                    $0.processIdentifier != getpid() && !$0.isTerminated && ($0.launchDate ?? .distantFuture) < ownLaunch
                }) {
                    AppInstanceLock.activateExisting()
                    return
                }
            } catch {
                fputs("iScreen: unable to acquire per-user instance lock; refusing duplicate launch.\n", stderr)
                return
            }
        }
        let app = NSApplication.shared
        let delegate = AppDelegate()
        app.delegate = delegate
        withExtendedLifetime((delegate, instance)) { app.run() }
    }
}
