import AppKit

@main
struct MacOSNotificationsSmoke {
    static func main() throws {
        // Metadata-only probe: never accesses titles, values, descriptions or source app labels.
        if CommandLine.arguments.contains("--metadata-status") {
            let reader = NotificationCenterReader()
            var done = false
            reader.scan(includeContents: false) { result in
                let outcome: String
                switch result {
                case .denied: outcome = "denied"
                case .unavailable: outcome = "unavailable"
                case .snapshot(let items): outcome = "snapshot items=\(items.count)"
                }
                print("trusted=\(NotificationCenterReader.authorized) result=\(outcome) windows=\(reader.stats.windows) visited=\(reader.stats.visited) cards=\(reader.stats.cards) limited=\(reader.stats.limited)")
                done = true
            }
            let deadline = Date().addingTimeInterval(4)
            while !done && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.05))
            }
            precondition(done, "metadata probe timed out")
            return
        }
        precondition(NotificationCenterReader.canonicalApplicationID("bundleIdentifier=dev.example.app,threadIdentifier=0") == "dev.example.app")
        precondition(NotificationCenterReader.canonicalApplicationID("bundleIdentifier=dev.example.app,threadIdentifier=another") == "dev.example.app")
        precondition(NotificationCenterReader.canonicalApplicationID("bundleIdentifier=com.apple.ScreenTimeNotifications") == "com.apple.ScreenTimeNotifications")
        precondition(NotificationCenterReader.canonicalApplicationID("dev.example.app") == "dev.example.app")
        precondition(NotificationCenterReader.canonicalApplicationID("threadIdentifier=unknown") == "")
        func item(_ id: String, transient: Bool) -> NotificationCenterReader.Item {
            NotificationCenterReader.Item(app_id: "fixture.app", app_name: "Fixture", os_notification_id: id,
                                          title: id, subtitle: "", body: "synthetic", timestamp: 0, isTransient: transient)
        }
        precondition(NotificationCenterReader.isTransientCard(marker: "AXNotificationCenterBanner", inNotificationList: false))
        precondition(!NotificationCenterReader.isTransientCard(marker: "AXNotificationCenterBanner", inNotificationList: true))
        precondition(!NotificationCenterReader.isTransientCard(marker: "NotificationListItem", inNotificationList: false))
        precondition(!NotificationCenterReader.isTransientCard(marker: "AXNotificationCenterAlert", inNotificationList: true))
        let old = item("stored", transient: false)
        let banner = item("banner", transient: true)
        let batches = NotificationCenterReader.forwardingSnapshots([old, banner], prime: true)
        precondition(batches.count == 2)
        precondition(batches[0].prime && batches[0].items.map(\.os_notification_id) == ["stored"])
        precondition(!batches[1].prime && batches[1].items.map(\.os_notification_id) == ["stored", "banner"])
        let new = item("new", transient: false)
        let next = NotificationCenterReader.forwardingSnapshots([old, new], prime: false)
        precondition(next.count == 1 && !next[0].prime)
        precondition(next[0].items.map(\.os_notification_id) == ["stored", "new"])
        let empty = NotificationCenterReader.forwardingSnapshots([], prime: true)
        precondition(empty.count == 2 && empty.allSatisfy { $0.items.isEmpty })
        // Empty scans/live banners do not prove history is exposed. Baseline the first list
        // separately so opening Notification Center cannot replay historical cards into paid AI.
        let firstList = NotificationCenterReader.forwardingSnapshots([old, new], prime: false, primeList: true)
        precondition(firstList.count == 2 && firstList[0].prime && !firstList[1].prime)
        precondition(firstList[0].items.map(\.os_notification_id) == ["stored", "new"])
        let encoded = try JSONSerialization.jsonObject(with: JSONEncoder().encode(batches[1].items)) as! [[String: Any]]
        precondition(encoded[0]["isTransient"] as? Bool == false)
        precondition(encoded[1]["isTransient"] as? Bool == true)
        print("PASS: stored baseline, first banner, subsequent list cards, empty baseline, encoded metadata")
    }
}
