import AppKit
import InputMethodKit

let app = NSApplication.shared

guard let server = IMKServer(
    name: "CangJieIM",
    bundleIdentifier: Bundle.main.bundleIdentifier
) else {
    fputs("cangjie-im: failed to start IMKServer\n", stderr)
    exit(1)
}

_ = server

app.run()
