import Foundation
import QarchShared

private final class SecureRedirect: NSObject, URLSessionTaskDelegate {
 func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
  completionHandler(request.url?.scheme?.lowercased() == "https" ? request : nil)
 }
}
enum Feed {
 static func session(port:Int?) -> URLSession {
  let config = URLSessionConfiguration.ephemeral
  if let port { config.connectionProxyDictionary = ["SOCKSEnable":1,"SOCKSProxy":"127.0.0.1","SOCKSPort":port] }
  return URLSession(configuration:config,delegate:SecureRedirect(),delegateQueue:nil)
 }
 static func clean(_ input:String) -> String {
  input.trimmingCharacters(in:CharacterSet.whitespacesAndNewlines.union(CharacterSet(charactersIn:"﻿")))
 }
 static func matches(_ input:String) -> Bool { qm_is_subscription(clean(input)) != 0 }
 static func unwrap(_ input:String) -> String {
  let raw = clean(input)
  for prefix in ["qarch://import?data=","qarch://?data=","qarch://"] where raw.lowercased().hasPrefix(prefix) {
   return clean(String(raw.dropFirst(prefix.count)).removingPercentEncoding ?? raw)
  }
  return raw
 }
}
extension Store {
 func subscriptionSession() throws -> URLSession {
  if saved.preferences.viaVPN == true {
   guard active != nil else { throw QarchError("Connect before refreshing or turn off VPN-only updates in Settings") }
   return Feed.session(port:saved.preferences.port)
  }
  return Feed.session(port:nil)
 }
 func ingest(_ input:String,name:String = "",explicit:Bool = false,replacing:UUID? = nil,
             fetch:((String) async throws -> String)? = nil) async throws -> UUID? {
  guard !busy else { throw QarchError("Wait for the current operation to finish") }
  busy = true; defer { busy = false }
  let raw = Feed.unwrap(input)
  guard raw.utf8.count <= 4194304, !raw.utf8.contains(0) else { throw QarchError("Invalid or oversized input") }
  guard explicit || Feed.matches(raw) else { try add(raw); return nil }
  guard let url = URL(string:raw), url.scheme?.lowercased() == "https", let host = url.host, !host.isEmpty,
        url.user == nil, !raw.contains(where:{$0.isWhitespace}) else { throw QarchError("Use an HTTPS subscription URL") }
  let address = String(raw.prefix(while:{$0 != "#"}))
  var group = saved.subscriptions.first { $0.url.split(separator:"#").first.map(String.init) == address }
   ?? Subscription(name:host,url:address)
  if !Feed.clean(name).isEmpty { group.name = Feed.clean(name) }
  let body:String
  do {
   if let fetch { body = try await fetch(address) } else { body = try await download(address) }
  } catch let failure as QarchError { throw failure }
  catch { throw QarchError("Subscription download failed. Check your network and subscription URL.") }
  let rows = try await Task.detached { try Profile.parse(Feed.clean(body)) }.value
  let previous = saved.profiles.filter { $0.subscription == group.id }
  var known = [String:Profile]()
  for item in previous { known[item.link + "|" + item.outbound] = item }
  var seen = Set<String>(), fresh = [Profile]()
  for var item in rows {
   let key = item.link + "|" + item.outbound
   guard seen.insert(key).inserted else { continue }
   item.subscription = group.id
   fresh.append(known[key] ?? item)
  }
  guard let first = fresh.first else { throw QarchError("No servers in subscription") }
  if let active, active == replacing || (previous.contains { $0.id == active } && !fresh.contains { $0.id == active }) {
   throw QarchError("Disconnect before replacing the active server")
  }
  var next = saved
  group.updated = Date()
  if let i = next.subscriptions.firstIndex(where:{$0.id == group.id}) { next.subscriptions[i] = group }
  else { next.subscriptions.append(group) }
  next.profiles.removeAll { $0.subscription == group.id || $0.id == replacing }
  next.profiles += fresh
  if !next.profiles.contains(where:{$0.id == next.selected}) || (previous.isEmpty && active == nil) {
   next.selected = fresh.first(where:{$0.supported})?.id ?? first.id
  }
  saved = next
  log("Subscription updated · "+String(fresh.count)+" servers")
  return group.id
 }
 func forget(_ group:Subscription) {
  guard !busy, !saved.profiles.contains(where:{$0.subscription == group.id && $0.id == active}) else { error = "Disconnect first"; return }
  var next = saved
  next.subscriptions.removeAll { $0.id == group.id }
  next.profiles.removeAll { $0.subscription == group.id }
  if !next.profiles.contains(where:{$0.id == next.selected}) { next.selected = next.profiles.first?.id }
  saved = next
 }
}
