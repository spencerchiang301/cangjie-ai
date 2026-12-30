// swift-tools-version: 5.9
import PackageDescription

let package = Package(
    name: "CangJieIM",
    platforms: [.macOS(.v13)],
    targets: [
        .executableTarget(
            name: "CangJieIM",
            path: "Sources",
            exclude: ["Info.plist"],
            linkerSettings: [
                .linkedFramework("InputMethodKit"),
                .linkedFramework("AppKit"),
                .linkedFramework("Carbon"),
            ]
        ),
    ]
)
