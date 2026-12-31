import XCTest
@testable import QarchMac
final class ConfigurationTests: XCTestCase {
 let link = "vless://00000000-0000-4000-8000-000000000001@example.com:443?security=tls&type=tcp#Example"
 func testSharedParserAndConfiguration() throws {
  let profiles = try Profile.parse(link)
  XCTAssertEqual(profiles.count,1); XCTAssertEqual(profiles[0].name,"Example")
  XCTAssertTrue(profiles[0].supported)
  var preferences = Preferences(); preferences.bypassDomains = "example.org\nexample.net"; preferences.bypassIPs = "192.0.2.0/24"
  XCTAssertTrue(profiles[0].usesXray)
  let data = try Configuration.build(profile:profiles[0],preferences:preferences,bridge:XrayBridge(port:31001))
  let config = try XCTUnwrap(JSONSerialization.jsonObject(with:data) as? [String:Any])
  let inbound = try XCTUnwrap((config["inbounds"] as? [[String:Any]])?.first)
  XCTAssertEqual(inbound["listen"] as? String,"127.0.0.1")
  XCTAssertEqual(inbound["listen_port"] as? Int,2080)
  let route = try XCTUnwrap(config["route"] as? [String:Any])
  XCTAssertEqual((route["rules"] as? [[String:Any]])?.count,3)
  XCTAssertEqual(route["final"] as? String,"proxy")
 }
 func testBase64AndDedupInput() throws {
  let encoded = Data((link+"\n"+link.replacingOccurrences(of:"Example",with:"Second")).utf8).base64EncodedString()
  XCTAssertEqual(try Profile.parse(encoded).count,2)
 }
 func testDeepLinkImportIsCaseInsensitive() throws {
  let encoded = try XCTUnwrap(link.addingPercentEncoding(withAllowedCharacters: .alphanumerics))
  for prefix in ["qarch://import?data=", "QARCH://IMPORT?DATA=", "qarch://?data=", "qarch://"] {
   let profiles = try Profile.parse(prefix + encoded)
   XCTAssertEqual(profiles.count, 1)
   XCTAssertEqual(profiles.first?.name, "Example")
  }
  XCTAssertThrowsError(try Profile.parse("qarch:/import?data=" + encoded))
 }
 func testInvalidInputIsRejected() {
  XCTAssertThrowsError(try Profile.parse("not a server link"))
 }
 func testPortAndXrayFailExplicitly() throws {
  var profile = try XCTUnwrap(Profile.parse(link).first)
  var preferences = Preferences(); preferences.port = 0
  XCTAssertThrowsError(try Configuration.build(profile:profile,preferences:preferences))
  profile.supported = false
  XCTAssertThrowsError(try Configuration.build(profile:profile,preferences:Preferences()))
 }
 func testBackupRoundTripKeepsCredentials() throws {
  var state = SavedState(); state.profiles = try Profile.parse(link)
  let restored = try JSONDecoder().decode(SavedState.self,from:JSONEncoder().encode(state))
  XCTAssertEqual(restored.profiles,state.profiles)
 }
}

final class CoreLifecycleTests: XCTestCase {
 @MainActor func testNativeCoreReadinessAndDisconnect() async throws {
  guard let path = ProcessInfo.processInfo.environment["QARCH_TEST_CORE_PATH"] else { throw XCTSkip("Run macos/build.sh to provide the native core") }
  let core = CoreProcess(executable:URL(fileURLWithPath:path))
  let config = Data(#"{"log":{"disabled":true},"inbounds":[{"type":"mixed","listen":"127.0.0.1","listen_port":0}],"outbounds":[{"type":"direct","tag":"direct"}]}"#.utf8)
  try await core.start(config)
  XCTAssertTrue(core.process?.isRunning == true)
  await core.stop()
  XCTAssertFalse(core.process?.isRunning == true)
 }
}
