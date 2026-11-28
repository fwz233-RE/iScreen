import ServiceManagement

/// macOS 13+ login item, registered only from the user's explicit toggle.
enum LoginItem {
    static var enabled: Bool {
        let status = SMAppService.mainApp.status
        return status == .enabled || status == .requiresApproval
    }

    static var registered: Bool { SMAppService.mainApp.status == .enabled }

    static var detail: String {
        switch SMAppService.mainApp.status {
        case .enabled: return "登录 macOS 后在菜单栏启动，并自动恢复 USB 服务。"
        case .requiresApproval: return "请在「系统设置 → 通用 → 登录项」批准 iScreen。"
        case .notFound: return "系统未找到登录项；如注册失败，请把 iScreen.app 放到「应用程序」后重试。"
        default: return "登录 macOS 后在菜单栏启动；已保存密钥时自动连接圆屏。"
        }
    }

    static func setEnabled(_ enabled: Bool) throws {
        if enabled, !Self.enabled {
            try SMAppService.mainApp.register()
        } else if !enabled, Self.enabled {
            try SMAppService.mainApp.unregister()
        }
    }
}
