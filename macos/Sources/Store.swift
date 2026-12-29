import AppKit
import Foundation
import Network

@MainActor final class Store: ObservableObject {
 @Published var saved = SavedState() { didSet { persist() } }
 @Published var active: UUID?; @Published var busy = false; @Published var error: String?
 @Published var events: [String] = []; @Published var connectedAt: Date?
 @Published var updateURL: URL?; @Published var recovery = false
 let core = CoreProcess(); let proxy = SystemProxy()
 static let version = "1.1.1-macos.1"
 private var persistence = true
 init(preview: Bool = false) {
  persistence = !preview
  if preview { return }
  let url = Disk.directory.appendingPathComponent("state.json")
  if FileManager.default.fileExists(atPath:url.path) {
   do { saved = try JSONDecoder().decode(SavedState.self,from:Data(contentsOf:url)) }
   catch { self.error = "Saved settings could not be read. The original file has been preserved." }
  }
  core.onExit = { [weak self] in
   guard let self = self else { return }
   self.active = nil; self.connectedAt = nil; self.log("Core stopped")
   Task { await self.recover() }
  }
  Task { recovery = await proxy.hasBackup() }
 }
 func persist() {
  guard persistence else { return }
  do { try Disk.write(try JSONEncoder().encode(saved),to:"state.json") }
  catch { self.error = "Settings could not be saved" }
 }
 func log(_ text: String) {
  events.append(Date().formatted(date:.omitted,time:.standard)+"  "+text)
  if events.count > 200 { events.removeFirst(events.count-200) }
 }
 func add(_ text: String, subscription: UUID? = nil) throws {
  var profiles = try Profile.parse(text)
  profiles = profiles.map { item in var p = item; p.subscription = subscription; return p }
  if let subscription = subscription { saved.profiles.removeAll { $0.subscription == subscription } }
  for profile in profiles where !saved.profiles.contains(where: { $0.link == profile.link && $0.outbound == profile.outbound }) { saved.profiles.append(profile) }
  if saved.selected == nil { saved.selected = saved.profiles.first?.id }
  log("Imported "+String(profiles.count)+" profiles")
 }
 func toggle(_ id: UUID) async {
  guard !busy else { return }; busy = true; defer { busy = false }
  if active == id { await disconnect(); return }
  if active != nil { await disconnect() }
  guard let profile = saved.profiles.first(where:{$0.id == id}) else { return }
  saved.selected = id
  do {
   if await proxy.hasBackup() { throw QarchError("Restore the previous system proxy session first") }
   let config = try Configuration.build(profile:profile,preferences:saved.preferences)
   try await core.start(config)
   if saved.preferences.systemProxy { try await proxy.enable(port:saved.preferences.port) }
   guard core.process?.isRunning == true else { throw QarchError("The core stopped during connection setup") }
   active = id; connectedAt = Date(); log("Connected")
  } catch {
   await core.stop(); await recover(); self.error = error.localizedDescription
   log("Connection failed")
  }
 }
 func disconnect() async {
  // Restore network settings before stopping the local proxy.
  await recover(); await core.stop(); active = nil; connectedAt = nil; log("Disconnected")
 }
 func recover() async {
  do { try await proxy.restore() } catch { self.error = "macOS proxy restoration needs your approval. Use Restore system proxy." }
  recovery = await proxy.hasBackup()
 }
 func remove(_ profile: Profile) async {
  guard !busy else { return }
  busy = true; defer { busy = false }
  if active == profile.id { await disconnect() }
  saved.profiles.removeAll { $0.id == profile.id }
  if saved.selected == profile.id { saved.selected = saved.profiles.first?.id }
 }
 func download(_ raw: String) async throws -> String {
  guard let url = URL(string:raw), url.scheme?.lowercased() == "https", url.host != nil else { throw QarchError("Enter an HTTPS subscription URL") }
  var request = URLRequest(url:url); request.timeoutInterval = 30
  request.setValue("Qarch/"+Self.version,forHTTPHeaderField:"User-Agent")
  let (bytes,response) = try await URLSession.shared.bytes(for:request)
  guard let response = response as? HTTPURLResponse, response.statusCode == 200, response.url?.scheme == "https" else { throw QarchError("The subscription server did not return an HTTPS success response") }
  var data = Data()
  for try await byte in bytes {
   if data.count >= 4*1024*1024 { throw QarchError("Subscription exceeds 4 MB") }
   data.append(byte)
  }
  guard let text = String(data:data,encoding:.utf8) else { throw QarchError("Subscription is not UTF-8 text") }
  return text
 }
 func refresh(_ subscription: Subscription) async {
  guard !busy else { return }; busy = true; defer { busy = false }
  do {
   let text = try await download(subscription.url)
   _ = try Profile.parse(text) // Validate before removing existing entries or disconnecting.
   if saved.profiles.contains(where:{$0.id == active && $0.subscription == subscription.id}) { await disconnect() }
   try add(text,subscription:subscription.id)
   if let index = saved.subscriptions.firstIndex(where:{$0.id == subscription.id}) { saved.subscriptions[index].updated = Date() }
  } catch { self.error = error.localizedDescription }
 }
 func latency(_ profile: Profile) async {
  guard let port = NWEndpoint.Port(rawValue:UInt16(clamping:profile.port)), profile.port > 0 else { return }
  let start = Date()
  let ms: Int = await withCheckedContinuation { continuation in
   let queue = DispatchQueue(label:"Qarch.latency"), connection = NWConnection(host:NWEndpoint.Host(profile.host),port:port,using:.tcp)
   var finished = false
   func finish(_ result: Int) {
    guard !finished else { return }; finished = true; connection.stateUpdateHandler = nil; connection.cancel(); continuation.resume(returning:result)
   }
   connection.stateUpdateHandler = { state in
    switch state { case .ready: finish(max(1,Int(Date().timeIntervalSince(start)*1000))); case .failed: finish(-1); default: break }
   }
   connection.start(queue:queue)
   queue.asyncAfter(deadline:.now()+4) { finish(-1) }
  }
  if let index = saved.profiles.firstIndex(where:{$0.id == profile.id}) { saved.profiles[index].latency = ms }
 }
 struct Release: Decodable { var tag_name: String; var html_url: String; var draft: Bool; var assets: [Asset] }
 struct Asset: Decodable { var name: String }
 func checkUpdates() async {
  do {
   var request = URLRequest(url:URL(string:"https://api.github.com/repos/parsico/Qarch/releases?per_page=20")!)
   request.timeoutInterval = 20; request.setValue("Qarch/"+Self.version,forHTTPHeaderField:"User-Agent")
   let (data,response) = try await URLSession.shared.data(for:request)
   guard (response as? HTTPURLResponse)?.statusCode == 200 else { throw QarchError("GitHub update check failed") }
   let releases = try JSONDecoder().decode([Release].self,from:data)
   let latest = releases.first { !$0.draft && $0.assets.contains { $0.name.hasPrefix("Qarch-macOS-") && $0.name.hasSuffix(".zip") } }
   if let latest = latest, latest.tag_name.trimmingCharacters(in:CharacterSet(charactersIn:"v")).compare(Self.version,options:.numeric) == .orderedDescending,
    latest.html_url.hasPrefix("https://github.com/parsico/Qarch/releases/tag/") { updateURL = URL(string:latest.html_url) }
   log(updateURL == nil ? "Qarch is up to date" : "An update is available")
  } catch { log("Update check unavailable") }
 }
}
