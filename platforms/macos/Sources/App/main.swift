import AppKit
import Carbon
import InputMethodKit

let connectionName = Bundle.main.object(forInfoDictionaryKey: "InputMethodConnectionName") as? String
    ?? "com.cangjie-ai.inputmethod.CangJieIM_Connection"

DaemonSupervisor.shared.startIfNeeded()

NotificationCenter.default.addObserver(
    forName: NSApplication.willTerminateNotification,
    object: nil,
    queue: nil
) { _ in
    DaemonSupervisor.shared.stop()
}

signal(SIGTERM) { _ in
    DaemonSupervisor.shared.stop()
    exit(0)
}

guard let bundleID = Bundle.main.bundleIdentifier,
      let server = IMKServer(name: connectionName, bundleIdentifier: bundleID) else {
    fputs("cangjie-im: failed to start IMKServer (connection=\(connectionName))\n", stderr)
    DaemonSupervisor.shared.stop()
    exit(1)
}

_ = server

NSApplication.shared.run()
