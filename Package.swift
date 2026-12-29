// swift-tools-version: 5.9
import PackageDescription
let package = Package(name: "QarchMac", platforms: [.macOS(.v13)], products: [
 .executable(name: "Qarch", targets: ["QarchMac"])
], targets: [
 .target(name: "QarchShared", path: ".", exclude: ["third_party", "build", "dist", "release", "assets", "resources", "docs", "tests", "installer", "runtime", "scripts", ".devura", ".github", "core", "macos/Sources", "macos/Tests"], sources: [
  "src/util/str_util.c", "src/util/json.c", "src/util/persian_obfs.c",
  "src/core/models.c", "src/core/policy.c", "src/core/link_parser.c",
  "src/core/config_gen.c", "macos/Bridge/QarchBridge.c"
 ], publicHeadersPath: "macos/Bridge/include", cSettings: [.headerSearchPath("src")]),
 .executableTarget(name: "QarchMac", dependencies: ["QarchShared"], path: "macos/Sources"),
 .testTarget(name: "QarchMacTests", dependencies: ["QarchMac"], path: "macos/Tests")
])
