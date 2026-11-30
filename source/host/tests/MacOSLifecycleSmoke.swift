import AppKit
import Darwin

@main
struct MacOSLifecycleSmoke {
    static func child(_ arguments: [String]) -> Int32 {
        guard arguments.count == 3 else { return 99 }
        do {
            let lock = try AppInstanceLock(directory: URL(fileURLWithPath: arguments[2]))
            guard lock.acquired else { return 10 }
            if arguments[1] == "--hold" {
                print("READY")
                fflush(stdout)
                _ = readLine() // Parent can end us with SIGKILL to verify crash release.
            }
            return 0
        } catch { return 11 }
    }

    static func probe(_ directory: URL) throws -> Int32 {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: CommandLine.arguments[0])
        process.arguments = ["--probe", directory.path]
        try process.run()
        process.waitUntilExit()
        return process.terminationStatus
    }

    static func expect(_ condition: Bool, _ message: String = "expectation failed") {
        precondition(condition, message)
    }

    static func main() throws {
        if CommandLine.arguments.count > 1 { exit(child(CommandLine.arguments)) }
        let root = FileManager.default.temporaryDirectory.appendingPathComponent("iscreen-lifecycle-\(UUID())")
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let directory = root.appendingPathComponent("lock")

        var first: AppInstanceLock? = try AppInstanceLock(directory: directory)
        expect(first!.acquired)
        expect(try probe(directory) == 10, "other process must not acquire same user's lock")
        let second = try AppInstanceLock(directory: directory)
        expect(!second.acquired)
        first = nil
        expect(try probe(directory) == 0, "closing owner releases lock, without unlinking")

        // Unsafe lock files must fail closed, not cause a duplicate service to start.
        let unsafe = root.appendingPathComponent("unsafe")
        try FileManager.default.createDirectory(at: unsafe, withIntermediateDirectories: true)
        try FileManager.default.createSymbolicLink(at: unsafe.appendingPathComponent("desktop-instance.lock"),
                                                  withDestinationURL: directory.appendingPathComponent("desktop-instance.lock"))
        expect(try probe(unsafe) == 11)

        let holder = Process()
        let ready = Pipe()
        let input = Pipe()
        holder.executableURL = URL(fileURLWithPath: CommandLine.arguments[0])
        holder.arguments = ["--hold", directory.path]
        holder.standardOutput = ready
        holder.standardInput = input
        try holder.run()
        expect(ready.fileHandleForReading.availableData == Data("READY\n".utf8))
        expect(try probe(directory) == 10)
        kill(holder.processIdentifier, SIGKILL)
        holder.waitUntilExit()
        expect(try probe(directory) == 0, "crash must release singleton lock")

        let sleeper = Process()
        sleeper.executableURL = URL(fileURLWithPath: "/bin/sleep")
        sleeper.arguments = ["10"]
        try sleeper.run()
        let monitor = try ProcessExitMonitor(pid: sleeper.processIdentifier)
        expect(!monitor.wait(timeout: 0), "timeout must never count as observed process exit")
        expect(sleeper.isRunning)
        DispatchQueue.global().asyncAfter(deadline: .now() + 0.1) { sleeper.terminate() }
        expect(monitor.wait(timeout: 3), "must observe actual process exit")
        sleeper.waitUntilExit()
        expect(AppRelaunch.run(arguments: ["test", "--relaunch-after", "invalid"]) == 1)
        expect(AppRelaunch.run(arguments: ["test", "--relaunch-after", String(getpid())]) == 1)
        print("macOS lifecycle smoke: passed")
    }
}
