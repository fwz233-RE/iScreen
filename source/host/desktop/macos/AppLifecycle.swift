import AppKit
import Darwin

/// One lock per user, shared by every installed/test copy. Never unlink a held lock:
/// replacing its inode would allow another process to acquire a different lock.
final class AppInstanceLock {
    private var descriptor: Int32 = -1
    private(set) var acquired = false

    init(directory: URL) throws {
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true,
                                                attributes: [.posixPermissions: 0o700])
        let path = directory.appendingPathComponent("desktop-instance.lock").path
        descriptor = open(path, O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0o600)
        guard descriptor >= 0 else { throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO) }
        var info = stat()
        guard fstat(descriptor, &info) == 0, info.st_uid == getuid(),
              (info.st_mode & S_IFMT) == S_IFREG, info.st_nlink == 1 else {
            close(descriptor)
            descriptor = -1
            throw POSIXError(.EACCES)
        }
        if flock(descriptor, LOCK_EX | LOCK_NB) == 0 {
            acquired = true
        } else if errno != EWOULDBLOCK && errno != EAGAIN {
            let error = POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
            close(descriptor)
            descriptor = -1
            throw error
        }
    }

    deinit { if descriptor >= 0 { close(descriptor) } }

    static let activation = Notification.Name("dev.iscreen.desktop.activate-existing")
    static var userObject: String { String(getuid()) }

    static func activateExisting() {
        DistributedNotificationCenter.default().postNotificationName(activation, object: userObject,
                                                                     userInfo: nil, deliverImmediately: true)
        // The notification opens settings, including for accessory apps with no visible window.
        for app in NSRunningApplication.runningApplications(withBundleIdentifier: "dev.iscreen.desktop")
            where app.processIdentifier != getpid() {
            app.activate(options: [])
        }
    }
}

/// Query the GUI process itself: a CLI child may inherit Terminal's TCC grant,
/// which says nothing about the app launched by Finder/LaunchServices.
enum AppNotificationStatus {
    static let request = Notification.Name("dev.iscreen.desktop.notification-status.request")
    static let reply = Notification.Name("dev.iscreen.desktop.notification-status.reply")

    static func queryRunningApp(test: Bool = false) -> String? {
        let center = DistributedNotificationCenter.default()
        let id = UUID().uuidString
        var report: String?
        let observer = center.addObserver(forName: reply, object: id, queue: .main) { event in
            report = event.userInfo?["report"] as? String
        }
        defer { center.removeObserver(observer) }
        center.postNotificationName(request, object: AppInstanceLock.userObject,
                                    userInfo: ["requestID": id, "test": test], deliverImmediately: true)
        let deadline = Date().addingTimeInterval(3)
        while report == nil && Date() < deadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.05))
        }
        return report
    }
}

/// Register for the old process's exit BEFORE asking it to terminate. A timeout is
/// failure, not permission to launch a second instance. No shell, sleep, or open -n.
final class ProcessExitMonitor {
    private let descriptor: Int32

    init(pid: pid_t) throws {
        guard pid > 1, pid != getpid() else { throw POSIXError(.EINVAL) }
        let queue = kqueue()
        guard queue >= 0 else { throw POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO) }
        descriptor = queue
        var event = kevent(ident: UInt(pid), filter: Int16(EVFILT_PROC), flags: UInt16(EV_ADD | EV_ONESHOT),
                           fflags: UInt32(NOTE_EXIT), data: 0, udata: nil)
        guard kevent(queue, &event, 1, nil, 0, nil) == 0 else {
            let error = POSIXError(POSIXErrorCode(rawValue: errno) ?? .EIO)
            close(queue)
            throw error
        }
    }

    deinit { close(descriptor) }

    func wait(timeout: Int) -> Bool {
        var deadline = timespec(tv_sec: timeout, tv_nsec: 0)
        var event = kevent()
        // Conservatively fail on interruption; never launch without observing NOTE_EXIT.
        return kevent(descriptor, nil, 0, &event, 1, &deadline) == 1
            && event.filter == Int16(EVFILT_PROC) && event.fflags & UInt32(NOTE_EXIT) != 0
    }
}

/// Invoked only after the user chooses Restart. The parent waits for READY before
/// shutting down; this helper opens the bundle only after the parent's actual exit.
enum AppRelaunch {
    static func prepare(startService: Bool, completion: @escaping (Process?) -> Void) {
        guard let executable = Bundle.main.executableURL else { completion(nil); return }
        let helper = Process()
        let output = Pipe()
        helper.executableURL = executable
        helper.arguments = ["--relaunch-after", String(getpid()), "--settings"]
            + (startService ? ["--start-service"] : [])
        helper.standardInput = FileHandle.nullDevice
        helper.standardOutput = output
        helper.standardError = FileHandle.nullDevice
        do { try helper.run() } catch { completion(nil); return }
        // Poll on a utility queue: a broken helper cannot block the AppKit main thread.
        DispatchQueue.global(qos: .utility).async {
            let handle = output.fileHandleForReading
            defer { try? handle.close() }
            var descriptor = pollfd(fd: handle.fileDescriptor, events: Int16(POLLIN), revents: 0)
            var ready = false
            if poll(&descriptor, 1, 3000) > 0, descriptor.revents & Int16(POLLIN) != 0 {
                let data = handle.availableData
                ready = data == Data("READY\n".utf8) && helper.isRunning
            }
            if !ready, helper.isRunning { helper.terminate() }
            DispatchQueue.main.async { completion(ready ? helper : nil) }
        }
    }

    static func run(arguments: [String]) -> Int32 {
        guard let index = arguments.firstIndex(of: "--relaunch-after"), index + 1 < arguments.count,
              let pid = Int32(arguments[index + 1]), getppid() == pid,
              let monitor = try? ProcessExitMonitor(pid: pid) else { return 1 }
        print("READY")
        fflush(stdout)
        guard monitor.wait(timeout: 30) else { return 2 }
        let launch = Process()
        launch.executableURL = URL(fileURLWithPath: "/usr/bin/open")
        launch.arguments = ["-a", Bundle.main.bundlePath, "--args"]
            + arguments.filter { $0 == "--settings" || $0 == "--start-service" }
        launch.standardOutput = FileHandle.nullDevice
        launch.standardError = FileHandle.nullDevice
        do {
            try launch.run()
            launch.waitUntilExit()
            return launch.terminationStatus
        } catch { return 3 }
    }
}
