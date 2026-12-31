import Foundation
#if canImport(XCTest)
import XCTest
@testable import QarchMac
final class SubscriptionTests:XCTestCase {
 @MainActor func testSubscriptionFlow() async throws { try await subscriptionFlow() }
}
#else
@main enum Runner {
 @MainActor static func main() async throws { try await subscriptionFlow(); print("PASS subscription flow") }
}
#endif
@MainActor private func subscriptionFlow() async throws {
 let store = Store(preview:true)
 let url = "https://example.org:8443/sub/key?type=all&mode=1"
 let link = "vless://00000000-0000-4000-8000-000000000001@example.com:443?security=tls&type=tcp#Example"
 let second = link.replacingOccurrences(of:"example.com",with:"example.net")
 let payload = Data([link,second,link,url].joined(separator:"\n").utf8).base64EncodedString()
 guard Feed.matches(url), !Feed.matches("https://example.org:443"), !Feed.matches("http://user:pass@example.org:80"), (try? Profile.parse(url)) == nil else { throw QarchError("classification") }
 try store.add("https://example.org:443")
 let old = store.saved.selected
 guard store.legacy?.id == old else { throw QarchError("missing migration") }
 store.saved.preferences.approvedProxy = old
 guard store.legacy == nil else { throw QarchError("approved manual proxy") }
 store.saved.preferences.approvedProxy = nil
 do { _ = try await store.ingest(url,replacing:old) { _ in "<html>error</html>" } } catch {}
 guard store.legacy?.id == old && store.saved.subscriptions.isEmpty else { throw QarchError("failed replacement lost proxy") }
 let id = try await store.ingest(" \n"+url+"\n",replacing:old) { value in
  guard value == url else { throw QarchError("changed URL") }; return payload
 }
 guard id != nil, store.saved.subscriptions.count == 1, store.saved.profiles.count == 2, store.saved.profiles.allSatisfy({$0.subscription == id && $0.proto.uppercased() != "HTTP"}) else { throw QarchError("wrong nodes") }
 let selected = store.saved.selected
 _ = try await store.ingest(url) { _ in second+"\n"+link }
 guard store.saved.selected == selected, store.saved.subscriptions.count == 1 else { throw QarchError("unstable refresh") }
 let before = store.saved.profiles
 for invalid in ["",url,"<html>login</html>",Data(url.utf8).base64EncodedString()] {
  do { _ = try await store.ingest(url) { _ in invalid } } catch { continue }
  throw QarchError("invalid body accepted")
 }
 guard store.saved.profiles == before, store.active == nil else { throw QarchError("failed refresh mutated state") }
 _ = try await store.ingest(url+"2") { _ in link }
 guard store.saved.profiles.count == 3 else { throw QarchError("group isolation") }
 store.forget(store.saved.subscriptions[0])
 guard store.saved.profiles.count == 1 else { throw QarchError("group removal") }
}
