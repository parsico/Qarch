import XCTest
@testable import QarchMac

final class XrayTests:XCTestCase {
 let base = "vless://00000000-0000-4000-8000-000000000001@127.0.0.1:443?encryption=none&type="
 func testMigrationAndTransport() throws {
  for transport in ["tcp","xhttp","grpc","kcp","ws"] {
   var row = try XCTUnwrap(Profile.parse(base+transport).first)
   XCTAssertTrue(row.usesXray && row.supported)
   row.supported = false
   if transport == "tcp" { row.outbound = #"{"type":"vless"}"# }
   var state = SavedState(); state.profiles = [row]; state.selected = row.id
   let restored = try SavedState.load(JSONEncoder().encode(state))
   XCTAssertEqual(restored.selected,row.id)
   XCTAssertTrue(restored.profiles[0].usesXray && restored.profiles[0].supported)
  }
 }
 func testBridge() throws {
  typealias Object = [String:Any]
  let row = try XCTUnwrap(Profile.parse(base+"xhttp&path=%2Fdemo").first)
  let bridge = XrayBridge(port:34000)
  let data = try bridge.config(row,interface:"lo0")
  let root = try XCTUnwrap(JSONSerialization.jsonObject(with:data) as? Object)
  let inbound = try XCTUnwrap((root["inbounds"] as? [Object])?.first)
  XCTAssertEqual(inbound["listen"] as? String,"127.0.0.1")
  let settings = try XCTUnwrap(inbound["settings"] as? Object)
  XCTAssertEqual(settings["auth"] as? String,"password")
  let account = try XCTUnwrap((settings["accounts"] as? [Object])?.first)
  XCTAssertEqual(account["pass"] as? String,bridge.relay["password"] as? String)
  let out = try XCTUnwrap((root["outbounds"] as? [Object])?.first)
  let stream = try XCTUnwrap(out["streamSettings"] as? Object)
  XCTAssertEqual(stream["network"] as? String,"xhttp")
  XCTAssertEqual((stream["sockopt"] as? Object)?["interface"] as? String,"lo0")
  XCTAssertThrowsError(try Configuration.build(profile:row,preferences:Preferences()))
 }
}
