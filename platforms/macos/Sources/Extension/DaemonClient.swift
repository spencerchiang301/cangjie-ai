import Foundation

struct SmartQueryResult: Sendable {
    let exact: [String]
    let prefix: [String]
}

final class DaemonClient: @unchecked Sendable {
    private let socketPath: String

    init(socketPath: String = "\(NSHomeDirectory())/Library/Caches/cangjie-ai/daemon.sock") {
        self.socketPath = socketPath
    }

    func query(code: String) async -> [String] {
        await fetch(["type": "query", "code": code])
    }

    /// Context- and frequency-aware lookup returning exact matches + optional prefix previews.
    func querySmart(code: String, prevChar: String?, limit: Int = 9) async -> SmartQueryResult {
        var payload: [String: Any] = [
            "type": "query_smart",
            "code": code,
            "limit": limit,
        ]
        if let prevChar, !prevChar.isEmpty {
            payload["prev_char"] = prevChar
        }
        guard let resp = await send(payload) else {
            return SmartQueryResult(exact: [], prefix: [])
        }
        let exact = resp["exact"] as? [String] ?? []
        let prefix = resp["prefix"] as? [String] ?? []
        return SmartQueryResult(exact: exact, prefix: prefix)
    }

    /// Synchronous fallback for ultra-fast typists pressing Space before the async lookup lands.
    func querySmartSync(code: String, prevChar: String?, limit: Int = 9) -> SmartQueryResult {
        var payload: [String: Any] = [
            "type": "query_smart",
            "code": code,
            "limit": limit,
        ]
        if let prevChar, !prevChar.isEmpty {
            payload["prev_char"] = prevChar
        }
        guard let data = try? JSONSerialization.data(withJSONObject: payload),
              let line = String(data: data, encoding: .utf8),
              let resp = syncSend(line + "\n") else {
            return SmartQueryResult(exact: [], prefix: [])
        }
        let exact = resp["exact"] as? [String] ?? []
        let prefix = resp["prefix"] as? [String] ?? []
        return SmartQueryResult(exact: exact, prefix: prefix)
    }

    /// Predict likely next words/phrases continuing from `context`.
    func predict(context: String, limit: Int = 7) async -> [String] {
        await fetch(["type": "predict", "context": context, "limit": limit])
    }

    func queryPhrase(_ prefix: String, limit: Int = 5) async -> [String] {
        await fetch(["type": "query_phrase", "prefix": prefix, "limit": limit])
    }

    /// Memory-first completion; falls back to LLM when memory has few hits.
    func complete(context: String, limit: Int = 5) async -> [String] {
        await fetch(["type": "complete", "context": context, "limit": limit])
    }

    func recordPhrase(_ phrase: String) async {
        _ = await send(["type": "record_phrase", "phrase": phrase])
    }

    func recordCommit(code: String?, text: String, context: String) async {
        var payload: [String: Any] = [
            "type": "record_commit",
            "text": text,
            "context": context,
        ]
        if let code, !code.isEmpty {
            payload["code"] = code
        }
        _ = await send(payload)
    }

    // MARK: - Private

    private func fetch(_ payload: [String: Any]) async -> [String] {
        guard let resp = await send(payload) else { return [] }
        return resp["candidates"] as? [String] ?? []
    }

    private func send(_ payload: [String: Any]) async -> [String: Any]? {
        guard let data = try? JSONSerialization.data(withJSONObject: payload),
              let line = String(data: data, encoding: .utf8) else { return nil }
        let message = line + "\n"

        return await withCheckedContinuation { continuation in
            DispatchQueue.global(qos: .userInteractive).async { [self] in
                continuation.resume(returning: syncSend(message))
            }
        }
    }

    // Synchronous POSIX Unix-socket send/recv; runs off the main thread.
    private func syncSend(_ message: String) -> [String: Any]? {
        let fd = socket(AF_UNIX, SOCK_STREAM, 0)
        guard fd >= 0 else { return nil }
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
        guard rc == 0 else { return nil }

        _ = message.withCString { Darwin.write(fd, $0, strlen($0)) }

        var received = Data()
        var buf = [UInt8](repeating: 0, count: 65_536)
        while !received.contains(UInt8(ascii: "\n")) {
            let n = Darwin.read(fd, &buf, buf.count)
            guard n > 0 else { break }
            received.append(contentsOf: buf[0..<n])
        }

        return try? JSONSerialization.jsonObject(with: received) as? [String: Any]
    }
}
