import XCTest
@testable import QarchMac

final class TunnelTests:XCTestCase {
 func testLegacyProxyAndNewDefaults() throws {
  let legacy = try JSONEncoder().encode(Preferences(systemProxy:true))
  var p = try JSONDecoder().decode(Preferences.self,from:legacy)
  XCTAssertFalse(p.usesTunnel)
  XCTAssertTrue(p.systemProxy)
  p.usesTunnel = true
  XCTAssertFalse(p.systemProxy)
  XCTAssertTrue(SavedState().preferences.usesTunnel)
 }
 func testFixedRelay() async throws {
  XCTAssertThrowsError(try TunnelConfig.make(port:0))
  for quad9 in [true,false] {
   let data = try TunnelConfig.make(port:2080,quad9:quad9)
   let root = try XCTUnwrap(JSONSerialization.jsonObject(with:data) as? [String:Any])
   let tun = try XCTUnwrap((root["inbounds"] as? [[String:Any]])?.first)
   XCTAssertEqual(tun["type"] as? String,"tun")
   XCTAssertEqual(tun["auto_route"] as? Bool,true)
   XCTAssertEqual((tun["address"] as? [String])?.count,2)
   let socks = try XCTUnwrap((root["outbounds"] as? [[String:Any]])?.first)
   XCTAssertEqual(socks["server"] as? String,"127.0.0.1")
   if let path = ProcessInfo.processInfo.environment["QARCH_TEST_CORE_PATH"] {
    _ = try await command(path,["check","--config","/dev/stdin"],input:data)
   }
  }
 }
 func testAppRules() async throws {
  XCTAssertThrowsError(try TunnelConfig.make(port:2080,direct:"Safari"))
  let data = try TunnelConfig.make(port:2080,interface:"lo0",direct:"Mail",blocked:" Example Helper ")
  let root = try XCTUnwrap(JSONSerialization.jsonObject(with:data) as? [String:Any])
  let rules = try XCTUnwrap((root["route"] as? [String:Any])?["rules"] as? [[String:Any]])
  XCTAssertEqual(rules.first?["process_name"] as? [String],["Example Helper"])
  XCTAssertEqual(rules.last?["outbound"] as? String,"bypass")
  if let path = ProcessInfo.processInfo.environment["QARCH_TEST_CORE_PATH"] {
   _ = try await command(path,["check","--config","/dev/stdin"],input:data)
  }
 }
 func testNoDirectVPN() throws {
  var p = try XCTUnwrap(Profile.parse("vless://00000000-0000-4000-8000-000000000001@example.com:443?security=tls&type=tcp#Example").first)
  XCTAssertThrowsError(try Configuration.build(profile:p,preferences:SavedState().preferences))
  p.outbound = #"{"type":"direct"}"#
  XCTAssertThrowsError(try Configuration.build(profile:p,preferences:SavedState().preferences,interface:"en0"))
 }
}
