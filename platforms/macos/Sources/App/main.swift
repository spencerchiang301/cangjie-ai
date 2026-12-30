import AppKit
import Carbon
import InputMethodKit

let connectionName = Bundle.main.object(forInfoDictionaryKey: "InputMethodConnectionName") as? String
    ?? "com.cangjie-ai.inputmethod.CangJieIM_Connection"

guard let bundleID = Bundle.main.bundleIdentifier,
      let server = IMKServer(name: connectionName, bundleIdentifier: bundleID) else {
    fputs("cangjie-im: failed to start IMKServer (connection=\(connectionName))\n", stderr)
    exit(1)
}

_ = server

NSApplication.shared.run()
