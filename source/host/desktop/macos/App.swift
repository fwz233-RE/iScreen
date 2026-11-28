import AppKit
import ApplicationServices
import Darwin

// MARK: - Material Design You (HCT / OKLCH Perceptual Tonal Palette, Zero WKWebView Overhead)

struct M3Theme {
    let isDark: Bool
    let primary: NSColor
    let onPrimary: NSColor
    let primaryContainer: NSColor
    let onPrimaryContainer: NSColor
    let secondaryContainer: NSColor
    let onSecondaryContainer: NSColor
    let surface: NSColor
    let surfaceContainerLow: NSColor
    let surfaceContainer: NSColor
    let surfaceContainerHigh: NSColor
    let onSurface: NSColor
    let onSurfaceVariant: NSColor
    let outlineVariant: NSColor

    private static func srgbToLinear(_ v: CGFloat) -> Double {
        let d = Double(v)
        return d <= 0.04045 ? d / 12.92 : pow((d + 0.055) / 1.055, 2.4)
    }

    private static func linearToSrgb(_ v: Double) -> CGFloat {
        let c = max(0.0, min(1.0, v))
        let u = c <= 0.0031308 ? 12.92 * c : 1.055 * pow(c, 1.0 / 2.4) - 0.055
        return CGFloat(max(0.0, min(1.0, u)))
    }

    private static func oklchInGamut(_ tone: Double, _ chroma: Double, _ hueDeg: Double) -> (Bool, Double, Double, Double) {
        let L = max(0.0, min(1.0, tone / 100.0))
        let rad = hueDeg * .pi / 180.0
        let a = chroma * cos(rad), b = chroma * sin(rad)
        let l1 = L + 0.3963377774 * a + 0.2158037573 * b
        let m1 = L - 0.1055613458 * a - 0.0638541728 * b
        let s1 = L - 0.0894841775 * a - 1.2914855480 * b
        let l = l1 * l1 * l1, m = m1 * m1 * m1, s = s1 * s1 * s1
        let lr = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s
        let lg = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s
        let lb = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s
        let ok = (-0.0005...1.0005).contains(lr) && (-0.0005...1.0005).contains(lg) && (-0.0005...1.0005).contains(lb)
        return (ok, lr, lg, lb)
    }

    private static func tonal(_ hue: Double, _ chroma: Double, _ tone: Double) -> NSColor {
        if tone <= 0 { return .black }
        if tone >= 100 { return .white }
        let direct = oklchInGamut(tone, chroma, hue)
        if direct.0 {
            return NSColor(srgbRed: linearToSrgb(direct.1), green: linearToSrgb(direct.2), blue: linearToSrgb(direct.3), alpha: 1)
        }
        var lo = 0.0, hi = chroma
        var best = (tone / 100.0, tone / 100.0, tone / 100.0)
        for _ in 0..<16 {
            let mid = (lo + hi) * 0.5
            let probe = oklchInGamut(tone, mid, hue)
            if probe.0 { lo = mid; best = (probe.1, probe.2, probe.3) }
            else { hi = mid }
        }
        return NSColor(srgbRed: linearToSrgb(best.0), green: linearToSrgb(best.1), blue: linearToSrgb(best.2), alpha: 1)
    }

    static func build(seed: NSColor, dark: Bool) -> M3Theme {
        let rgb = seed.usingColorSpace(.sRGB) ?? NSColor(srgbRed: 0.40, green: 0.31, blue: 0.64, alpha: 1)
        let lr = srgbToLinear(rgb.redComponent), lg = srgbToLinear(rgb.greenComponent), lb = srgbToLinear(rgb.blueComponent)
        let l_ = cbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb)
        let m_ = cbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb)
        let s_ = cbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb)
        let a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_
        let b = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_
        let seedC = hypot(a, b)
        var hue = atan2(b, a) * 180.0 / .pi
        if hue < 0 { hue += 360.0 }
        let pc = max(0.11, min(0.20, seedC > 0.03 ? seedC : 0.13))
        let sc = pc * 0.36, nc = 0.014, nvc = 0.028
        return M3Theme(
            isDark: dark,
            primary: tonal(hue, pc, dark ? 80 : 40),
            onPrimary: tonal(hue, pc, dark ? 20 : 100),
            primaryContainer: tonal(hue, pc, dark ? 30 : 90),
            onPrimaryContainer: tonal(hue, pc, dark ? 90 : 10),
            secondaryContainer: tonal(hue, sc, dark ? 30 : 90),
            onSecondaryContainer: tonal(hue, sc, dark ? 90 : 10),
            surface: tonal(hue, nc, dark ? 6 : 98),
            surfaceContainerLow: tonal(hue, nc, dark ? 10 : 96),
            surfaceContainer: tonal(hue, nc, dark ? 12 : 94),
            surfaceContainerHigh: tonal(hue, nc, dark ? 17 : 92),
            onSurface: tonal(hue, nc, dark ? 90 : 10),
            onSurfaceVariant: tonal(hue, nvc, dark ? 80 : 30),
            outlineVariant: tonal(hue, nvc, dark ? 30 : 80)
        )
    }
}

final class M3ContainerBox: NSView {
    var cornerRadius: CGFloat = 16
    var fillColor: NSColor = .windowBackgroundColor { didSet { needsDisplay = true } }
    var borderColor: NSColor = .clear { didSet { needsDisplay = true } }

    override var isFlipped: Bool { true }

    override func draw(_ dirtyRect: NSRect) {
        let path = NSBezierPath(roundedRect: bounds.insetBy(dx: 0.5, dy: 0.5), xRadius: cornerRadius, yRadius: cornerRadius)
        fillColor.setFill()
        path.fill()
        if borderColor.alphaComponent > 0 {
            borderColor.setStroke()
            path.lineWidth = 1
            path.stroke()
        }
    }
}

// MARK: - AppDelegate (Low-Memory AppKit + NSPopover Quick Card + 4-Rail M3 Settings + AXObserver)

final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate {
    private var statusItem: NSStatusItem!
    private let popover = NSPopover()
    private var settingsWindow: NSWindow?

    private let worker = WorkerController()
    private var quitting = false
    private var displayAwake = true
    private var sessionUnlocked = true

    // Persistent preferences (non-secret in UserDefaults; API Key in macOS Keychain)
    private var themeMode = UserDefaults.standard.string(forKey: "themeMode") ?? "system"
    private var seedId = UserDefaults.standard.string(forKey: "seedId") ?? "system"
    private var autoModeByScreen = UserDefaults.standard.object(forKey: "autoModeByScreen") as? Bool ?? true
    private var manualMode = UserDefaults.standard.string(forKey: "manualMode") ?? "sys_mic"
    private var notificationsPaused = false
    private var activeRail = 0
    private var statusMessage = "就绪 · 连接 USB 圆屏后点击启动服务"
    private var deviceSummary = "等待检测 USB 圆屏"
    private var recentRecords: [String] = []
    private var rules: [RuleConfigItem] = [
        RuleConfigItem(id: "im-direct", text: "当收到联系人私聊、群聊重要提及或需要及时回复的即时消息时提醒我，忽略营销广告与公众号推文", enabled: true),
        RuleConfigItem(id: "task-finish", text: "当后台构建、开发工具或长耗时任务完成、异常中断或等待确认时提醒我", enabled: true),
        RuleConfigItem(id: "schedule-alert", text: "当日程会议即将开始或出现重要系统告警时提醒我，忽略软件更新促销与普通后台同步提示", enabled: true)
    ]

    // Live UI references (released when window closes to keep idle memory < 15 MB)
    private weak var lblWindowStatus: NSTextField?
    private weak var lblPopoverMode: NSTextField?
    private var axObserver: AXObserver?

    func applicationDidFinishLaunching(_ notification: Notification) {
        signal(SIGPIPE, SIG_IGN)
        NSApp.setActivationPolicy(.accessory)
        loadRulesFromDefaults()
        setupStatusBarAndPopover()
        observeWorkspaceDisplayAndTheme()
        setupAXBannerObserverIfTrusted()

        worker.onStatus = { [weak self] state, message in
            guard let self else { return }
            if state == "ready" || state == "waiting" { self.deviceSummary = message }
            self.statusMessage = "\(message)"
            self.lblWindowStatus?.stringValue = self.statusMessage
            self.statusItem.button?.toolTip = "iScreen — \(message)"
        }
        worker.onEvent = { [weak self] state, message, _ in
            guard let self else { return }
            if state == "card-pushed" || state == "scan-record" || state == "rule-skip" {
                let prefix = state == "card-pushed" ? "★ " : "· "
                self.recentRecords.insert(prefix + message, at: 0)
                if self.recentRecords.count > 12 { self.recentRecords.removeLast() }
                if self.settingsWindow != nil { self.rebuildSettingsContent() }
            }
        }
        worker.onRunningChange = { [weak self] _ in
            guard let self else { return }
            if self.popover.isShown { self.rebuildPopoverContent() }
            if self.settingsWindow != nil { self.rebuildSettingsContent() }
        }
        worker.onStopped = { [weak self] in
            guard let self, self.quitting else { return }
            NSApp.reply(toApplicationShouldTerminate: true)
        }
    }

    private func currentTheme() -> M3Theme {
        let sysDark = NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let dark = themeMode == "dark" ? true : (themeMode == "light" ? false : sysDark)
        let seed: NSColor
        switch seedId {
        case "iris": seed = NSColor(srgbRed: 124/255, green: 140/255, blue: 248/255, alpha: 1)
        case "terracotta": seed = NSColor(srgbRed: 229/255, green: 142/255, blue: 107/255, alpha: 1)
        case "jade": seed = NSColor(srgbRed: 27/255, green: 217/255, blue: 116/255, alpha: 1)
        case "ocean": seed = NSColor(srgbRed: 14/255, green: 165/255, blue: 233/255, alpha: 1)
        default: seed = NSColor.controlAccentColor
        }
        return M3Theme.build(seed: seed, dark: dark)
    }

    private func setupStatusBarAndPopover() {
        let mainMenu = NSMenu()
        let editItem = NSMenuItem(title: "Edit", action: nil, keyEquivalent: "")
        let edit = NSMenu(title: "Edit")
        edit.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        edit.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        editItem.submenu = edit
        mainMenu.addItem(editItem)
        NSApp.mainMenu = mainMenu

        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.variableLength)
        if let image = NSImage(systemSymbolName: "circle.grid.cross.fill", accessibilityDescription: "iScreen") {
            image.isTemplate = true
            statusItem.button?.image = image
        } else {
            statusItem.button?.title = "iScreen"
        }
        statusItem.button?.target = self
        statusItem.button?.action = #selector(togglePopover(_:))
        popover.behavior = .transient
        popover.animates = true
    }

    @objc private func togglePopover(_ sender: Any?) {
        if popover.isShown {
            popover.performClose(sender)
            popover.contentViewController = nil // Free popover view tree immediately when closed
            return
        }
        rebuildPopoverContent()
        if let button = statusItem.button {
            popover.show(relativeTo: button.bounds, of: button, preferredEdge: .minY)
        }
    }

    private func rebuildPopoverContent() {
        let t = currentTheme()
        let vc = NSViewController()
        let root = M3ContainerBox(frame: NSRect(x: 0, y: 0, width: 344, height: 396))
        root.cornerRadius = 28
        root.fillColor = t.surfaceContainerLow

        let pill = M3ContainerBox(frame: NSRect(x: 16, y: 16, width: 312, height: 46))
        pill.cornerRadius = 23
        pill.fillColor = t.primaryContainer
        let effMode = autoModeByScreen ? ((displayAwake && sessionUnlocked) ? "sys_mic" : "wake_word") : manualMode
        let modeText = !worker.isRunning ? "未启动" : (effMode == "wake_word" ? "小智唤醒模式" : "电脑麦克风模式")
        let lblPill = makeLabel("●  iScreen · \(modeText)", size: 13, bold: true, color: t.onPrimaryContainer)
        lblPill.frame = NSRect(x: 16, y: 13, width: 280, height: 20)
        pill.addSubview(lblPill)
        lblPopoverMode = lblPill
        root.addSubview(pill)

        let runBtn = NSButton(title: worker.isRunning ? "停止后台服务" : "启动后台服务", target: self, action: #selector(toggleRun))
        runBtn.bezelStyle = .rounded
        runBtn.frame = NSRect(x: 16, y: 74, width: 312, height: 34)
        root.addSubview(runBtn)

        let chkAuto = NSButton(checkboxWithTitle: "根据屏幕亮灭自动切换模式", target: self, action: #selector(onToggleAutoScreen(_:)))
        chkAuto.state = autoModeByScreen ? .on : .off
        chkAuto.frame = NSRect(x: 20, y: 120, width: 300, height: 24)
        let btnSwitchMode = NSButton(title: effMode == "sys_mic" ? "手动切至：「小智同学」唤醒模式" : "手动切至：电脑麦克风模式", target: self, action: #selector(onFlipManualMode))
        btnSwitchMode.bezelStyle = .rounded
        btnSwitchMode.frame = NSRect(x: 16, y: 150, width: 312, height: 28)
        let chkPause = NSButton(checkboxWithTitle: "暂停通知提醒（免打扰）", target: self, action: #selector(onTogglePause(_:)))
        chkPause.state = notificationsPaused ? .on : .off
        chkPause.frame = NSRect(x: 20, y: 184, width: 300, height: 24)
        root.addSubview(chkAuto)
        root.addSubview(btnSwitchMode)
        root.addSubview(chkPause)

        let recentBox = M3ContainerBox(frame: NSRect(x: 16, y: 216, width: 312, height: 118))
        recentBox.cornerRadius = 16
        recentBox.fillColor = t.surfaceContainer
        recentBox.borderColor = t.outlineVariant
        let hdr = makeLabel("最近扫描命中摘要", size: 11.5, bold: true, color: t.onSurfaceVariant)
        hdr.frame = NSRect(x: 12, y: 10, width: 280, height: 18)
        recentBox.addSubview(hdr)
        for i in 0..<3 {
            let line = i < recentRecords.count ? recentRecords[i] : (i == 0 ? "暂无记录（仅扫描 macOS 通知中心）" : "")
            let rl = makeLabel(line, size: 11.5, bold: false, color: t.onSurface)
            rl.frame = NSRect(x: 12, y: 34 + CGFloat(i) * 24, width: 288, height: 20)
            rl.lineBreakMode = .byTruncatingTail
            recentBox.addSubview(rl)
        }
        root.addSubview(recentBox)

        let btnSettings = NSButton(title: "打开完整设置…", target: self, action: #selector(openSettingsWindow))
        btnSettings.bezelStyle = .rounded
        btnSettings.frame = NSRect(x: 16, y: 348, width: 206, height: 32)
        let btnQuit = NSButton(title: "退出", target: self, action: #selector(quitApp))
        btnQuit.bezelStyle = .rounded
        btnQuit.frame = NSRect(x: 232, y: 348, width: 96, height: 32)
        root.addSubview(btnSettings)
        root.addSubview(btnQuit)

        vc.view = root
        popover.contentSize = root.frame.size
        popover.contentViewController = vc
    }

    @objc private func openSettingsWindow() {
        popover.performClose(nil)
        popover.contentViewController = nil
        if settingsWindow == nil {
            let win = NSWindow(
                contentRect: NSRect(x: 0, y: 0, width: 820, height: 540),
                styleMask: [.titled, .closable, .miniaturizable, .fullSizeContentView],
                backing: .buffered,
                defer: false
            )
            win.title = "iScreen · Material You"
            win.titlebarAppearsTransparent = true
            win.isReleasedWhenClosed = false
            win.delegate = self
            win.center()
            settingsWindow = win
        }
        rebuildSettingsContent()
        NSApp.activate(ignoringOtherApps: true)
        settingsWindow?.makeKeyAndOrderFront(nil)
    }

    func windowWillClose(_ notification: Notification) {
        // Release heavy view hierarchy when settings window closes to keep idle footprint minimal
        settingsWindow?.contentView = NSView()
        settingsWindow = nil
    }

    private func rebuildSettingsContent() {
        guard let win = settingsWindow else { return }
        let t = currentTheme()
        win.appearance = NSAppearance(named: t.isDark ? .darkAqua : .aqua)
        let root = M3ContainerBox(frame: NSRect(x: 0, y: 0, width: 820, height: 540))
        root.cornerRadius = 0
        root.fillColor = t.surface

        // Left M3 Navigation Rail
        let rail = M3ContainerBox(frame: NSRect(x: 0, y: 0, width: 118, height: 540))
        rail.cornerRadius = 0
        rail.fillColor = t.surfaceContainerLow
        let items = [("◉ 设备状态", 0), ("◈ 通知规则", 1), ("☁ 云端配对", 2), ("◐ 个性化", 3)]
        for (title, idx) in items {
            let btn = NSButton(title: title, target: self, action: #selector(selectRail(_:)))
            btn.tag = idx
            btn.bezelStyle = .recessed
            btn.showsBorderOnlyWhileMouseInside = (idx != activeRail)
            btn.frame = NSRect(x: 10, y: 52 + CGFloat(idx) * 48, width: 98, height: 36)
            rail.addSubview(btn)
        }
        root.addSubview(rail)

        // Content Card Area
        let content = M3ContainerBox(frame: NSRect(x: 136, y: 42, width: 664, height: 454))
        content.cornerRadius = 20
        content.fillColor = t.surfaceContainerLow
        content.borderColor = t.outlineVariant
        populateActiveRailPage(content, theme: t)
        root.addSubview(content)

        let lblStatus = makeLabel(statusMessage, size: 12, bold: false, color: t.onSurfaceVariant)
        lblStatus.frame = NSRect(x: 138, y: 506, width: 660, height: 20)
        lblWindowStatus = lblStatus
        root.addSubview(lblStatus)

        win.contentView = root
    }

    private func populateActiveRailPage(_ host: NSView, theme t: M3Theme) {
        if activeRail == 0 {
            let h1 = makeLabel("设备与系统通知权限", size: 16, bold: true, color: t.onSurface)
            h1.frame = NSRect(x: 24, y: 20, width: 400, height: 24)
            let dev = makeLabel(deviceSummary, size: 13, bold: false, color: t.onSurfaceVariant)
            dev.frame = NSRect(x: 24, y: 52, width: 600, height: 22)
            let runBtn = NSButton(title: worker.isRunning ? "停止服务" : "启动服务", target: self, action: #selector(toggleRun))
            runBtn.bezelStyle = .rounded
            runBtn.frame = NSRect(x: 24, y: 86, width: 120, height: 32)

            let effMode = autoModeByScreen ? ((displayAwake && sessionUnlocked) ? "sys_mic" : "wake_word") : manualMode
            let modeBtn1 = NSButton(title: effMode == "sys_mic" ? "● 电脑麦克风模式" : "电脑麦克风模式", target: self, action: #selector(selectSysMicMode))
            modeBtn1.bezelStyle = .rounded
            modeBtn1.frame = NSRect(x: 164, y: 86, width: 180, height: 32)
            let modeBtn2 = NSButton(title: effMode == "wake_word" ? "● 「小智同学」唤醒模式" : "「小智同学」唤醒模式", target: self, action: #selector(selectWakeWordMode))
            modeBtn2.bezelStyle = .rounded
            modeBtn2.frame = NSRect(x: 354, y: 86, width: 200, height: 32)

            let chkAuto = NSButton(checkboxWithTitle: "根据屏幕亮灭自动切换模式（亮屏直通电脑麦克风 / 息屏启用小智唤醒）", target: self, action: #selector(onToggleAutoScreen(_:)))
            chkAuto.state = autoModeByScreen ? .on : .off
            chkAuto.frame = NSRect(x: 24, y: 136, width: 580, height: 24)
            let chkPause = NSButton(checkboxWithTitle: "暂停通知提醒（纯享艺术免打扰）", target: self, action: #selector(onTogglePause(_:)))
            chkPause.state = notificationsPaused ? .on : .off
            chkPause.frame = NSRect(x: 24, y: 168, width: 420, height: 24)

            let trusted = AXIsProcessTrusted()
            let permText = trusted
                ? "辅助功能权限（NotificationCenter 扫描）：已授权 ✓"
                : "辅助功能权限：未授权（macOS 需开启辅助功能以只读扫描系统通知列表）"
            let permLbl = makeLabel(permText, size: 13, bold: true, color: t.onSurface)
            permLbl.frame = NSRect(x: 24, y: 224, width: 600, height: 22)
            let permBtn = NSButton(title: "请求辅助功能授权并打开系统设置", target: self, action: #selector(requestAccessibilityPermission))
            permBtn.bezelStyle = .rounded
            permBtn.frame = NSRect(x: 24, y: 254, width: 240, height: 32)

            for v in [h1, dev, runBtn, modeBtn1, modeBtn2, chkAuto, chkPause, permLbl, permBtn] { host.addSubview(v) }
        } else if activeRail == 1 {
            let h1 = makeLabel("自然语言提醒规则 & 最近识别记录", size: 16, bold: true, color: t.onSurface)
            h1.frame = NSRect(x: 24, y: 20, width: 500, height: 24)
            host.addSubview(h1)
            for (idx, rule) in rules.enumerated() {
                let chk = NSButton(checkboxWithTitle: rule.text, target: self, action: #selector(onToggleRuleItem(_:)))
                chk.tag = idx
                chk.state = rule.enabled ? .on : .off
                chk.frame = NSRect(x: 24, y: 58 + CGFloat(idx) * 30, width: 610, height: 24)
                host.addSubview(chk)
            }
            let recentText = recentRecords.isEmpty ? "等待新系统通知到达（历史已读通知自动去重）" : recentRecords.joined(separator: "\n")
            let recentView = makeLabel(recentText, size: 12, bold: false, color: t.onSurfaceVariant)
            recentView.frame = NSRect(x: 24, y: 196, width: 616, height: 210)
            host.addSubview(recentView)
        } else if activeRail == 2 {
            let h1 = makeLabel("云端服务凭据（Keychain 安全托管）与虚拟麦克风", size: 16, bold: true, color: t.onSurface)
            h1.frame = NSRect(x: 24, y: 20, width: 520, height: 24)
            let kLbl = makeLabel("DeepSeek API Key：", size: 13, bold: false, color: t.onSurface)
            kLbl.frame = NSRect(x: 24, y: 62, width: 200, height: 20)
            let keyField = NSSecureTextField(frame: NSRect(x: 24, y: 86, width: 420, height: 26))
            keyField.stringValue = KeychainStore.loadApiKey()
            keyField.placeholderString = "sk-..."
            keyField.identifier = NSUserInterfaceItemIdentifier("apiKeyField")

            let pLbl = makeLabel("BaoCode 一次性手机配对链接（已配对可留空）：", size: 13, bold: false, color: t.onSurface)
            pLbl.frame = NSRect(x: 24, y: 128, width: 380, height: 20)
            let pairField = NSSecureTextField(frame: NSRect(x: 24, y: 152, width: 420, height: 26))
            pairField.identifier = NSUserInterfaceItemIdentifier("pairField")

            let saveBtn = NSButton(title: "保存至 Keychain", target: self, action: #selector(saveCredentialsFromWindow))
            saveBtn.bezelStyle = .rounded
            saveBtn.frame = NSRect(x: 24, y: 194, width: 150, height: 32)

            for v in [h1, kLbl, keyField, pLbl, pairField, saveBtn] { host.addSubview(v) }
        } else {
            let h1 = makeLabel("Material Design You 动态取色与低内存驻留", size: 16, bold: true, color: t.onSurface)
            h1.frame = NSRect(x: 24, y: 20, width: 520, height: 24)
            host.addSubview(h1)
            let seeds = [("system", "跟随系统"), ("iris", "●"), ("terracotta", "●"), ("jade", "●"), ("ocean", "●")]
            for (idx, item) in seeds.enumerated() {
                let b = NSButton(title: item.1, target: self, action: #selector(selectSeed(_:)))
                b.identifier = NSUserInterfaceItemIdentifier(item.0)
                b.bezelStyle = .rounded
                b.frame = NSRect(x: 24 + CGFloat(idx) * 96, y: 68, width: 88, height: 32)
                host.addSubview(b)
            }
            let note = makeLabel("纯原生 AppKit + CoreGraphics 渲染：零 WKWebView 进程开销，关闭设置窗即释放视图层级。", size: 12.5, bold: false, color: t.onSurfaceVariant)
            note.frame = NSRect(x: 24, y: 132, width: 600, height: 40)
            host.addSubview(note)
        }
    }

    private func makeLabel(_ text: String, size: CGFloat, bold: Bool, color: NSColor) -> NSTextField {
        let f = NSTextField(wrappingLabelWithString: text)
        f.font = bold ? .boldSystemFont(ofSize: size) : .systemFont(ofSize: size)
        f.textColor = color
        f.drawsBackground = false
        f.isBezeled = false
        f.isEditable = false
        return f
    }

    @objc private func selectRail(_ sender: NSButton) {
        activeRail = sender.tag
        rebuildSettingsContent()
    }

    @objc private func selectSeed(_ sender: NSButton) {
        if let id = sender.identifier?.rawValue {
            seedId = id
            UserDefaults.standard.set(id, forKey: "seedId")
            rebuildSettingsContent()
        }
    }

    @objc private func saveCredentialsFromWindow() {
        guard let content = settingsWindow?.contentView else { return }
        if let kf = findField(in: content, id: "apiKeyField") {
            _ = KeychainStore.saveApiKey(kf.stringValue.trimmingCharacters(in: .whitespacesAndNewlines))
            statusMessage = "已通过 macOS Keychain 安全保存 DeepSeek API Key。"
            lblWindowStatus?.stringValue = statusMessage
        }
    }

    private func findField(in view: NSView, id: String) -> NSTextField? {
        if view.identifier?.rawValue == id, let tf = view as? NSTextField { return tf }
        for sub in view.subviews {
            if let found = findField(in: sub, id: id) { return found }
        }
        return nil
    }

    @objc private func requestAccessibilityPermission() {
        let options = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary
        _ = AXIsProcessTrustedWithOptions(options)
        setupAXBannerObserverIfTrusted()
        rebuildSettingsContent()
    }

    @objc private func onTogglePause(_ sender: NSButton) {
        notificationsPaused = (sender.state == .on)
        pushLiveConfig()
    }

    @objc private func onToggleAutoScreen(_ sender: NSButton) {
        autoModeByScreen = (sender.state == .on)
        UserDefaults.standard.set(autoModeByScreen, forKey: "autoModeByScreen")
        pushLiveConfig()
        if popover.isShown { rebuildPopoverContent() }
        if settingsWindow != nil { rebuildSettingsContent() }
    }

    @objc private func onFlipManualMode() {
        let cur = autoModeByScreen ? ((displayAwake && sessionUnlocked) ? "sys_mic" : "wake_word") : manualMode
        manualMode = (cur == "sys_mic") ? "wake_word" : "sys_mic"
        autoModeByScreen = false
        UserDefaults.standard.set(false, forKey: "autoModeByScreen")
        UserDefaults.standard.set(manualMode, forKey: "manualMode")
        pushLiveConfig()
        if popover.isShown { rebuildPopoverContent() }
        if settingsWindow != nil { rebuildSettingsContent() }
    }

    @objc private func selectSysMicMode() {
        manualMode = "sys_mic"
        autoModeByScreen = false
        UserDefaults.standard.set(false, forKey: "autoModeByScreen")
        UserDefaults.standard.set(manualMode, forKey: "manualMode")
        pushLiveConfig()
        rebuildSettingsContent()
    }

    @objc private func selectWakeWordMode() {
        manualMode = "wake_word"
        autoModeByScreen = false
        UserDefaults.standard.set(false, forKey: "autoModeByScreen")
        UserDefaults.standard.set(manualMode, forKey: "manualMode")
        pushLiveConfig()
        rebuildSettingsContent()
    }

    @objc private func onToggleRuleItem(_ sender: NSButton) {
        let idx = sender.tag
        guard rules.indices.contains(idx) else { return }
        rules[idx].enabled = (sender.state == .on)
        saveRulesToDefaults()
        pushLiveConfig()
    }

    private func saveRulesToDefaults() {
        if let data = try? JSONEncoder().encode(rules) {
            UserDefaults.standard.set(data, forKey: "rules")
        }
    }

    private func loadRulesFromDefaults() {
        if let data = UserDefaults.standard.data(forKey: "rules"),
           let loaded = try? JSONDecoder().decode([RuleConfigItem].self, from: data),
           !loaded.isEmpty {
            rules = loaded
        }
    }

    private func pushLiveConfig() {
        let rulesJson = rules.map { ["id": $0.id, "text": $0.text, "enabled": $0.enabled] as [String: Any] }
        worker.sendCommand([
            "cmd": "update_config",
            "auto_mode_by_screen": autoModeByScreen,
            "manual_mode": manualMode,
            "notifications_paused": notificationsPaused,
            "rules": rulesJson
        ])
    }

    @objc private func toggleRun() {
        if worker.isRunning {
            worker.stop()
            return
        }
        let savedKey = KeychainStore.loadApiKey().trimmingCharacters(in: .whitespacesAndNewlines)
        var pairCode = ""
        if let content = settingsWindow?.contentView, let pf = findField(in: content, id: "pairField") {
            pairCode = pf.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
            pf.stringValue = ""
        }
        guard !savedKey.isEmpty else {
            activeRail = 2
            statusMessage = "请先在「云端配对」页填写并保存 DeepSeek API Key。"
            openSettingsWindow()
            return
        }
        setupAXBannerObserverIfTrusted()
        worker.start(WorkerConfiguration(
            pairing: pairCode,
            api_key: savedKey,
            auto_mode_by_screen: autoModeByScreen,
            manual_mode: manualMode,
            display_awake: displayAwake,
            session_unlocked: sessionUnlocked,
            rules: rules,
            notifications_paused: notificationsPaused,
            disabled_sources: nil
        ))
    }

    private func observeWorkspaceDisplayAndTheme() {
        let ws = NSWorkspace.shared.notificationCenter
        ws.addObserver(forName: NSWorkspace.screensDidSleepNotification, object: nil, queue: .main) { [weak self] _ in
            guard let self else { return }
            self.displayAwake = false
            self.worker.sendCommand(["cmd": "host_power", "display_awake": false, "session_unlocked": self.sessionUnlocked])
        }
        ws.addObserver(forName: NSWorkspace.screensDidWakeNotification, object: nil, queue: .main) { [weak self] _ in
            guard let self else { return }
            self.displayAwake = true
            self.worker.sendCommand(["cmd": "host_power", "display_awake": true, "session_unlocked": self.sessionUnlocked])
        }
        let dist = DistributedNotificationCenter.default()
        dist.addObserver(forName: NSNotification.Name("com.apple.screenIsLocked"), object: nil, queue: .main) { [weak self] _ in
            guard let self else { return }
            self.sessionUnlocked = false
            self.worker.sendCommand(["cmd": "host_power", "display_awake": self.displayAwake, "session_unlocked": false])
        }
        dist.addObserver(forName: NSNotification.Name("com.apple.screenIsUnlocked"), object: nil, queue: .main) { [weak self] _ in
            guard let self else { return }
            self.sessionUnlocked = true
            self.worker.sendCommand(["cmd": "host_power", "display_awake": self.displayAwake, "session_unlocked": true])
        }
        dist.addObserver(forName: NSNotification.Name("AppleInterfaceThemeChangedNotification"), object: nil, queue: .main) { [weak self] _ in
            if self?.settingsWindow != nil { self?.rebuildSettingsContent() }
        }
    }

    private func setupAXBannerObserverIfTrusted() {
        guard AXIsProcessTrusted() else { return }
        if let existing = axObserver {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(existing), .defaultMode)
            axObserver = nil
        }
        guard let ncApp = NSRunningApplication.runningApplications(withBundleIdentifier: "com.apple.notificationcenterui").first else {
            return
        }
        var obs: AXObserver?
        let callback: AXObserverCallback = { _, _, _, refcon in
            guard let refcon else { return }
            let me = Unmanaged<AppDelegate>.fromOpaque(refcon).takeUnretainedValue()
            // Wake background Python AX snapshotter immediately when a banner window appears
            me.worker.sendCommand(["cmd": "host_power", "display_awake": me.displayAwake, "session_unlocked": me.sessionUnlocked])
        }
        if AXObserverCreate(ncApp.processIdentifier, callback, &obs) == .success, let obs {
            let appElem = AXUIElementCreateApplication(ncApp.processIdentifier)
            let ptr = Unmanaged.passUnretained(self).toOpaque()
            AXObserverAddNotification(obs, appElem, kAXWindowCreatedNotification as CFString, ptr)
            AXObserverAddNotification(obs, appElem, kAXUIElementDestroyedNotification as CFString, ptr)
            CFRunLoopAddSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(obs), .defaultMode)
            axObserver = obs
        }
    }

    @objc private func quitApp() { NSApp.terminate(nil) }

    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        if let obs = axObserver {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), AXObserverGetRunLoopSource(obs), .defaultMode)
            axObserver = nil
        }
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
