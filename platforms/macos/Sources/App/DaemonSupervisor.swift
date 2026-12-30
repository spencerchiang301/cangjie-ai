import AppKit
import Foundation

/// Manages the embedded `cangjie-daemon` binary bundled inside `CangJieIM.app/Contents/Resources/`.
/// - If an external daemon is already listening on `daemon.sock` (e.g. a custom dev or Ollama instance),
///   this supervisor leaves it untouched.
/// - Otherwise, it launches the bundled daemon pointing at the bundled dictionaries and stores
///   user memory in `~/Library/Application Support/cangjie-ai/memory.db`.
final class DaemonSupervisor {
    static let shared = DaemonSupervisor()

    private let queue = DispatchQueue(label: "com.cangjie-ai.daemon-supervisor")
    private var process: Process?
    private var stopping = false

    private let cacheDir: URL
    private let dataDir: URL
    private let socketPath: String
    private let dbPath: String
    private let logPath: String

    private init() {
        let home = FileManager.default.homeDirectoryForCurrentUser
        self.cacheDir = home.appendingPathComponent("Library/Caches/cangjie-ai", isDirectory: true)
        self.dataDir = home.appendingPathComponent("Library/Application Support/cangjie-ai", isDirectory: true)
        self.socketPath = cacheDir.appendingPathComponent("daemon.sock").path
        self.dbPath = dataDir.appendingPathComponent("memory.db").path
        self.logPath = cacheDir.appendingPathComponent("daemon.log").path
    }

    func startIfNeeded() {
        queue.async { [self] in
            stopping = false
            ensureDirectories()
            if isSocketAlive() {
                return
            }
            launchBundledDaemon()
        }
    }

    func stop() {
        queue.sync { [self] in
            stopping = true
            if let proc = process, proc.isRunning {
                proc.terminate()
            }
            process = nil
        }
    }

    // MARK: - Private

    private func ensureDirectories() {
        let fm = FileManager.default
        try? fm.createDirectory(at: cacheDir, withIntermediateDirectories: true)
        try? fm.createDirectory(at: dataDir, withIntermediateDirectories: true)
    }

    private func isSocketAlive() -> Bool {
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { return false }
        defer { Darwin.close(fd) }

        var addr = sockaddr_un()
        addr.sun_family = sa_family_t(AF_UNIX)
        withUnsafeMutableBytes(of: &addr.sun_path) { dst in
            socketPath.utf8CString.withUnsafeBytes { src in
                dst.copyMemory(from: UnsafeRawBufferPointer(
                    start: src.baseAddress,
                    count: min(src.count, dst.count - 1)
                ))
            }
        }

        let rc = withUnsafePointer(to: addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                Darwin.connect(fd, $0, socklen_t(MemoryLayout<sockaddr_un>.size))
            }
        }
        return rc == 0
    }

    private func launchBundledDaemon() {
        guard let resURL = Bundle.main.resourceURL else { return }
        let daemonURL = resURL.appendingPathComponent("cangjie-daemon")
        let tableURL = resURL.appendingPathComponent("cangjie5.txt")
        let phrasesURL = resURL.appendingPathComponent("phrases_zh_hant.txt")

        guard FileManager.default.isExecutableFile(atPath: daemonURL.path),
              FileManager.default.fileExists(atPath: tableURL.path) else {
            fputs("cangjie-im: bundled daemon or table missing in \(resURL.path)\n", stderr)
            return
        }

        let proc = Process()
        proc.executableURL = daemonURL

        var env = ProcessInfo.processInfo.environment
        env["CANGJIE_TABLE"] = tableURL.path
        env["CANGJIE_PHRASES"] = phrasesURL.path
        env["CANGJIE_DB"] = dbPath
        env["CANGJIE_SOCKET"] = socketPath

        // Allow optional user overrides via ~/Library/Application Support/cangjie-ai/config.env
        let configFile = dataDir.appendingPathComponent("config.env")
        if let content = try? String(contentsOf: configFile, encoding: .utf8) {
            for rawLine in content.components(separatedBy: .newlines) {
                let line = rawLine.trimmingCharacters(in: .whitespaces)
                if line.isEmpty || line.hasPrefix("#") { continue }
                if let eq = line.firstIndex(of: "=") {
                    let key = String(line[..<eq]).trimmingCharacters(in: .whitespaces)
                    let val = String(line[line.index(after: eq)...]).trimmingCharacters(in: .whitespaces)
                    if !key.isEmpty {
                        env[key] = val
                    }
                }
            }
        }
        proc.environment = env

        if !FileManager.default.fileExists(atPath: logPath) {
            FileManager.default.createFile(atPath: logPath, contents: nil)
        }
        if let logHandle = FileHandle(forWritingAtPath: logPath) {
            logHandle.seekToEndOfFile()
            proc.standardOutput = logHandle
            proc.standardError = logHandle
        }

        proc.terminationHandler = { [weak self] _ in
            guard let self else { return }
            self.queue.asyncAfter(deadline: .now() + 1.0) {
                guard !self.stopping, !self.isSocketAlive() else { return }
                self.launchBundledDaemon()
            }
        }

        do {
            try proc.run()
            self.process = proc
        } catch {
            fputs("cangjie-im: failed to launch bundled daemon: \(error)\n", stderr)
        }
    }
}
