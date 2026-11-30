import AppKit
import ApplicationServices

/// Reads the accessibility tree of Notification Center only, without opening it or clicking any controls.
final class NotificationCenterReader {
    struct Item: Encodable {
        let platform = "darwin"
        let app_id: String
        let app_name: String
        let os_notification_id: String
        let title: String
        let subtitle: String
        let body: String
        let timestamp: Double
        let isTransient: Bool
    }

    enum Result {
        case denied, unavailable, snapshot([Item])
    }

    /// Prime only stored list entries, never the live banner that triggered the first scan.
    /// Subsequent snapshots include list cards too; the worker persistently deduplicates them.
    static func forwardingSnapshots(_ items: [Item], prime: Bool, primeList: Bool = false) -> [(items: [Item], prime: Bool)] {
        if prime || primeList {
            return [(items.filter { !$0.isTransient }, true), (items, false)]
        }
        return [(items, false)]
    }

    struct ScanStats {
        var windows = 0
        var visited = 0
        var cards = 0
        var limited = false
    }

    private(set) var stats = ScanStats()
    private let queue = DispatchQueue(label: "dev.iscreen.notification-center", qos: .utility)
    private static let bundleID = "com.apple.notificationcenterui"
    private static let cardMarkers: Set<String> = ["AXNotificationCenterAlert", "AXNotificationCenterBanner", "NotificationListItem"]

    static var sessionInteractive: Bool {
        guard CGDisplayIsAsleep(CGMainDisplayID()) == 0,
              let session = CGSessionCopyCurrentDictionary() as? [String: Any],
              session[kCGSessionOnConsoleKey as String] as? Bool == true else { return false }
        return session["CGSSessionScreenIsLocked"] as? Bool != true
    }

    static var authorized: Bool { AXIsProcessTrusted() }

    static func requestPermission() {
        let options = [kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String: true] as CFDictionary
        if !AXIsProcessTrustedWithOptions(options),
           let settings = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility") {
            NSWorkspace.shared.open(settings)
        }
    }

    func scan(includeContents: Bool = true, completion: @escaping (Result) -> Void) {
        guard Self.authorized else { completion(.denied); return }
        guard let app = NSRunningApplication.runningApplications(withBundleIdentifier: Self.bundleID).first else {
            completion(.unavailable)
            return
        }
        let pid = app.processIdentifier
        queue.async {
            let root = AXUIElementCreateApplication(pid)
            AXUIElementSetMessagingTimeout(root, 0.35)
            var stats = ScanStats()
            let result = Self.read(root, includeContents: includeContents, stats: &stats)
            DispatchQueue.main.async {
                self.stats = stats
                completion(result)
            }
        }
    }

    private static func read(_ root: AXUIElement, includeContents: Bool, stats: inout ScanStats) -> Result {
        guard let windows = attribute(root, kAXWindowsAttribute) as? [AXUIElement] else { return .unavailable }
        stats.windows = windows.count
        let deadline = ProcessInfo.processInfo.systemUptime + 1.8
        var visited = Set<AXUIElement>()
        var items: [Item] = []
        var stack = windows.reversed().map { ($0, 0, false) }
        while let (node, depth, inNotificationList) = stack.popLast(), visited.count < 360, items.count < 32 {
            guard ProcessInfo.processInfo.systemUptime < deadline else { break }
            guard visited.insert(node).inserted else { continue }
            let identifier = text(node, kAXIdentifierAttribute)
            let subrole = text(node, kAXSubroleAttribute)
            let role = text(node, kAXRoleAttribute)
            if let marker = [subrole, identifier, role].first(where: cardMarkers.contains) {
                stats.cards += 1
                let transient = isTransientCard(marker: marker, inNotificationList: inNotificationList)
                if !includeContents {
                    items.append(Item(app_id: "", app_name: "", os_notification_id: "", title: "", subtitle: "",
                                      body: "", timestamp: 0, isTransient: transient))
                } else if let item = readItem(node, identifier: identifier, transient: transient, deadline: deadline) {
                    items.append(item)
                }
            } else if depth < 14 {
                let list = inNotificationList || role == kAXScrollAreaRole
                stack.append(contentsOf: children(node).prefix(80).reversed().map { ($0, depth + 1, list) })
            }
        }
        stats.visited = visited.count
        stats.limited = !stack.isEmpty
        return .snapshot(items)
    }

    static func isTransientCard(marker: String, inNotificationList: Bool) -> Bool {
        // Sequoia reuses AXNotificationCenterBanner for old cards in its scrollable
        // history panel. Marker alone cannot distinguish a live banner from history.
        !inNotificationList && marker != "NotificationListItem"
    }

    private static func readItem(_ node: AXUIElement, identifier: String, transient: Bool, deadline: TimeInterval) -> Item? {
        // Only trust native text attributes/label descendants of an identified notification card.
        // Some macOS versions do not expose the originating app as a separate attribute, so also
        // inspect the card's descendants and ancestors before falling back to the icon label.
        let subrole = text(node, kAXSubroleAttribute)
        let source = resolveSource(node, deadline: deadline)
        var appID = source.id
        var appName = source.name
        if isSystemContainer(id: appID, name: appName) {
            if !source.label.isEmpty {
                appName = source.label
                appID = bundleIdentifier(named: appName)
            } else {
                appID = ""
            }
        }
        if appName.isEmpty, !source.label.isEmpty { appName = source.label }
        if appID.isEmpty, !appName.isEmpty, !isSystemContainer(id: "", name: appName) {
            appID = bundleIdentifier(named: appName)
        }
        let resolvedName = appName.isEmpty && !appID.isEmpty
            ? NSRunningApplication.runningApplications(withBundleIdentifier: appID).first?.localizedName ?? appID
            : appName
        let title = text(node, kAXTitleAttribute)
        let summary = text(node, kAXDescriptionAttribute)
        let value = text(node, kAXValueAttribute)
        // Sequoia exposes the visible banner text as an attributed string on the card.
        var fallback = attributedText(node)
        if fallback.isEmpty, let parent = parentElement(node) { fallback = attributedText(parent) }
        var fallbackLines = fallback.split(whereSeparator: \.isNewline)
            .map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }
            .filter { !$0.isEmpty }
        var fields: [String] = []
        var seen = Set<AXUIElement>([node])
        var stack = Array(children(node).reversed())
        while let child = stack.popLast(), fields.count < 4, seen.count < 28, ProcessInfo.processInfo.systemUptime < deadline {
            guard seen.insert(child).inserted else { continue }
            let role = text(child, kAXRoleAttribute)
            if role == kAXButtonRole || role == kAXMenuButtonRole { continue }
            if role == kAXStaticTextRole {
                let childValue = text(child, kAXValueAttribute)
                let childAttributed = attributedText(child)
                let field = childValue.isEmpty ? (childAttributed.isEmpty ? text(child, kAXTitleAttribute) : childAttributed) : childValue
                if !field.isEmpty, field != title, field != appName, !fields.contains(field) { fields.append(field) }
            } else {
                stack.append(contentsOf: children(child).prefix(16).reversed())
            }
        }
        var heading = title
        if heading.isEmpty {
            if !fields.isEmpty { heading = fields.removeFirst() }
            else if !fallbackLines.isEmpty { heading = fallbackLines.removeFirst() }
        }
        if fields.isEmpty, !value.isEmpty, value != heading { fields.append(value) }
        if fields.isEmpty, !fallbackLines.isEmpty { fields.append(contentsOf: fallbackLines) }
        if heading.isEmpty { heading = summary }
        fields = fields.filter { !$0.isEmpty && $0 != heading && $0 != title && $0 != appName }
        guard !heading.isEmpty || !fields.isEmpty else { return nil }
        let id = cardMarkers.contains(identifier) || identifier == subrole ? "" : identifier
        return Item(app_id: String(appID.prefix(120)), app_name: String((resolvedName.isEmpty ? "通知中心" : resolvedName).prefix(80)),
                    os_notification_id: String(id.prefix(120)), title: String(heading.prefix(160)), subtitle: "",
                    body: String(fields.joined(separator: " · ").prefix(250)), timestamp: Date().timeIntervalSince1970,
                    isTransient: transient)
    }

    /// AXStackingIdentifier is a grouping descriptor, not an application ID:
    /// bundleIdentifier=dev.example.app,threadIdentifier=conversation-1.
    /// The thread belongs to the notification; only the bundle belongs to the source.
    static func canonicalApplicationID(_ raw: String) -> String {
        let value = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if value.contains("=") {
            for field in value.split(separator: ",") {
                let pair = field.split(separator: "=", maxSplits: 1, omittingEmptySubsequences: false)
                if pair.count == 2, pair[0].trimmingCharacters(in: .whitespaces) == "bundleIdentifier" {
                    return pair[1].trimmingCharacters(in: .whitespacesAndNewlines)
                }
            }
            return ""
        }
        return value
    }

    static func applicationName(for identifier: String) -> String {
        guard !identifier.isEmpty else { return "" }
        if let name = NSRunningApplication.runningApplications(withBundleIdentifier: identifier).first?.localizedName {
            return name
        }
        if let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: identifier) {
            let bundle = Bundle(url: url)
            return bundle?.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String
                ?? bundle?.object(forInfoDictionaryKey: "CFBundleName") as? String
                ?? url.deletingPathExtension().lastPathComponent
        }
        return identifier
    }

    private static func sourceIdentity(_ element: AXUIElement) -> (id: String, name: String) {
        var identifier = canonicalApplicationID(text(element, "AXApplicationBundleIdentifier"))
        if identifier.isEmpty { identifier = canonicalApplicationID(text(element, "AXStackingIdentifier")) }
        var name = text(element, "AXApplicationName")
        if name.isEmpty, !identifier.isEmpty { name = applicationName(for: identifier) }
        return (identifier, name)
    }

    private static func resolveSource(_ node: AXUIElement, deadline: TimeInterval) -> (id: String, name: String, label: String) {
        var fallback: (String, String)?
        var label = ""
        var seen = Set<AXUIElement>()
        var stack: [(AXUIElement, Int)] = [(node, 0)]
        while let (element, depth) = stack.popLast(), seen.count < 80 {
            guard ProcessInfo.processInfo.systemUptime < deadline else { break }
            guard seen.insert(element).inserted else { continue }
            let (identifier, name) = sourceIdentity(element)
            if !identifier.isEmpty || !name.isEmpty {
                if isSystemContainer(id: identifier, name: name) {
                    if fallback == nil { fallback = (identifier, name) }
                } else {
                    return (identifier, name, "")
                }
            }
            if label.isEmpty, text(element, kAXRoleAttribute) == kAXImageRole {
                let description = text(element, kAXDescriptionAttribute)
                if !description.isEmpty { label = cleanAppLabel(description) }
            }
            if depth < 5 {
                stack.append(contentsOf: children(element).prefix(20).map { ($0, depth + 1) })
            }
        }

        var parent = parentElement(node)
        var steps = 0
        while let element = parent, steps < 7 {
            let (identifier, name) = sourceIdentity(element)
            if !identifier.isEmpty || !name.isEmpty {
                if !isSystemContainer(id: identifier, name: name) {
                    return (identifier, name, "")
                }
                if fallback == nil { fallback = (identifier, name) }
            }
            parent = parentElement(element)
            steps += 1
        }
        if let fallback { return (fallback.0, fallback.1, label) }
        return ("", "", label)
    }

    private static func parentElement(_ node: AXUIElement) -> AXUIElement? {
        guard let value = attribute(node, kAXParentAttribute),
              CFGetTypeID(value) == AXUIElementGetTypeID() else { return nil }
        return unsafeDowncast(value as AnyObject, to: AXUIElement.self)
    }

    private static func isSystemContainer(id: String, name: String) -> Bool {
        id == "com.apple.notificationcenterui" || name == "通知中心" || name == "Notification Center"
    }

    private static func cleanAppLabel(_ label: String) -> String {
        var value = label
        for suffix in [" App Icon", " app icon", " Icon", " icon", " 图标"] where value.hasSuffix(suffix) {
            value.removeLast(suffix.count)
        }
        value = value.trimmingCharacters(in: .whitespacesAndNewlines)
        return String(value.prefix(80))
    }

    private static func bundleIdentifier(named name: String) -> String {
        NSWorkspace.shared.runningApplications.first { $0.localizedName == name }?.bundleIdentifier ?? ""
    }

    private static func attribute(_ node: AXUIElement, _ name: String) -> CFTypeRef? {
        var value: CFTypeRef?
        return AXUIElementCopyAttributeValue(node, name as CFString, &value) == .success ? value : nil
    }

    private static func children(_ node: AXUIElement) -> [AXUIElement] {
        let name = kAXChildrenAttribute as CFString
        var children: CFArray?
        guard AXUIElementCopyAttributeValues(node, name, 0, 40, &children) == .success else { return [] }
        return (children as? [AXUIElement]) ?? []
    }

    private static func attributedText(_ node: AXUIElement) -> String {
        guard let value = attribute(node, "AXAttributedDescription") else { return "" }
        if let string = value as? String {
            return string.trimmingCharacters(in: .whitespacesAndNewlines)
        }
        if let attributed = value as? NSAttributedString {
            return attributed.string.trimmingCharacters(in: .whitespacesAndNewlines)
        }
        return ""
    }

    private static func text(_ node: AXUIElement, _ name: String) -> String {
        (attribute(node, name) as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
    }
}
