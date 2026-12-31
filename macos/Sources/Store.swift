import AppKit
import Foundation
import Network

@MainActor final class Store: ObservableObject {
 @Published var saved = SavedState() { didSet { persist() } }
 @Published var active: UUID?; @Published var busy = false; @Published var error: String?
 @Published var events: [String] = []; @Published var connectedAt: Date?
 @Published var updateURL: URL?; @Published var recovery = false
 let xray = XrayProcess()
 let core = CoreProcess(); let proxy = SystemProxy()
 nonisolated static let version = "1.1.1-macos.7"
 @Published var sockets:[String] = []
 @Published var shareAddress:String?
 @Published var sharePassword:String?
 var statsTask:Task<Void,Never>?
 var legacy:Profile? {
  guard saved.profiles.count == 1, saved.subscriptions.isEmpty, let item = saved.profiles.first, item.proto.uppercased() == "HTTP", item.link.lowercased().hasPrefix("https://"), saved.preferences.approvedProxy != item.id else { return nil }
  return item
 }
 let tunnel = Tunnel()
 @Published var downloadRate = "—"
 @Published var uploadRate = "—"
 @Published var history:[(Double,Double)] = []
 private var sample: Traffic?
 private var sampledAt = ProcessInfo.processInfo.systemUptime
 private var closing = false
 func shutdown() async {
  closing = true
  while busy { try? await Task.sleep(nanoseconds:100_000_000) }
  await disconnect()
  tunnel.releaseAuthorization()
 }
 private var persistence = true
 init(preview: Bool = false) {
  persistence = !preview
  if preview { return }
  let url = Disk.directory.appendingPathComponent("state.json")
  if FileManager.default.fileExists(atPath:url.path) {
   do { saved = try SavedState.load(Data(contentsOf:url)) }
   catch { self.error = "Saved settings could not be read. The original file has been preserved." }
  }
  if saved.preferences.remember == false { saved.selected = saved.profiles.first?.id }
  xray.onExit = { [weak self] in
   guard let self, !self.busy, self.active != nil else { return }
   self.busy = true
   Task { await self.disconnect(); self.error = "Xray stopped unexpectedly"; self.busy = false }
  }
  core.onExit = { [weak self] in
   guard let self = self else { return }
   self.endStats(); self.active = nil; self.connectedAt = nil; self.sample = nil
   self.downloadRate = "—"; self.uploadRate = "—"; self.log("Core stopped")
   Task { await self.tunnel.stop(); await self.xray.stop(); await self.recover() }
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
  if !saved.profiles.contains(where: { $0.id == saved.selected }) { saved.selected = saved.profiles.first?.id }
  log("Imported "+String(profiles.count)+" profiles")
 }
 func toggle(_ requested: UUID, automatic:Bool = false) async {
  var id = requested
  guard !busy, !closing else { return }; busy = true; defer { busy = false }
  if active == id { await disconnect(); return }
  if active != nil { await disconnect() }
  if automatic && saved.preferences.fastest == true {
   let group = saved.profiles.first { $0.id == id }?.subscription
   let rows = saved.profiles.filter { $0.subscription == group && $0.supported }
   await testBatch(rows)
   guard !closing, let best = saved.profiles.filter({ $0.subscription == group && $0.supported && ($0.latency ?? -1) > 0 }).min(by:{ $0.latency! < $1.latency! }) else { error = "No reachable server in this group"; return }
   id = best.id
  }
  guard let profile = saved.profiles.first(where:{$0.id == id}) else { return }
  saved.selected = id
  do {
   if await proxy.hasBackup() { throw QarchError("Restore the previous system proxy session first") }
   var p = saved.preferences
   p.sharingHost = shareAddress
   sharePassword = shareAddress == nil ? nil : UUID().uuidString.replacingOccurrences(of:"-",with:"")
   history.removeAll()
   let interface = p.usesTunnel ? try await TunnelConfig.route("1.1.1.1") : nil
   if interface?.hasPrefix("utun") == true { throw QarchError("Another VPN controls the internet route. Disconnect it before starting Qarch TUN.") }
   let bridge = profile.usesXray ? try await xray.start(profile,interface:interface) : nil
   if bridge != nil { log("Xray · "+profile.proto) }
   let config = try Configuration.build(profile:profile,preferences:p,interface:interface,sharingPassword:sharePassword,bridge:bridge)
   try await core.start(config)
   if p.usesTunnel {
    guard let relay = core.process, relay.isRunning else { throw QarchError("Local relay failed") }
    history.removeAll(); downloadRate = "—"; uploadRate = "—"
    log("Verifying server via HTTPS")
    try await verifyInternet(port:p.port)
    try await tunnel.start(core:core.executable,port:p.port,quad9:p.quad9 == true,interface:interface ?? "",direct:p.directApps ?? "",blocked:p.blockedApps ?? "",relay:relay.processIdentifier) { [weak self] in self?.record($0) }
    try await verifyInternet(port:nil)
    guard sample != nil else { throw QarchError("Tunnel stopped") }
   } else {
    try await verifyInternet(port:p.port)
    if p.systemProxy { try await proxy.enable(port:p.port) }
   }
   guard core.process?.isRunning == true, !profile.usesXray || xray.running else { throw QarchError("The core stopped during connection setup") }
   active = id; connectedAt = Date(); beginStats(); log("Connected · "+p.modeName)
  } catch {
   endStats(); await tunnel.stop(); sample = nil; await core.stop(); await xray.stop(); await recover(); self.error = error.localizedDescription
   log("Connection failed")
  }
 }
 func disconnect() async {
  endStats()
  await tunnel.stop(); sample = nil; downloadRate = "—"; uploadRate = "—"
  await recover(); await core.stop(); await xray.stop(); active = nil; connectedAt = nil; log("Disconnected")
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
 nonisolated func download(_ raw: String) async throws -> String {
  guard let url = URL(string:raw), url.scheme?.lowercased() == "https", url.host != nil else { throw QarchError("Enter an HTTPS subscription URL") }
  var request = URLRequest(url:url); request.timeoutInterval = 30
  request.setValue("Qarch/"+Self.version,forHTTPHeaderField:"User-Agent")
  let session = try await subscriptionSession()
  defer { session.finishTasksAndInvalidate() }
  let (bytes,response) = try await session.bytes(for:request)
  guard let response = response as? HTTPURLResponse, response.statusCode == 200, response.url?.scheme?.lowercased() == "https" else { throw QarchError("The subscription server did not return an HTTPS success response") }
  var data = Data()
  for try await byte in bytes {
   if data.count >= 4*1024*1024 { throw QarchError("Subscription exceeds 4 MB") }
   data.append(byte)
  }
  guard let text = String(data:data,encoding:.utf8) else { throw QarchError("Subscription is not UTF-8 text") }
  return Feed.clean(text)
 }
 func refresh(_ subscription: Subscription) async {
  do { _ = try await ingest(subscription.url,name:subscription.name,explicit:true) }
  catch { self.error = error.localizedDescription }
 }
 func testBatch(_ rows:[Profile]) async {
  for i in stride(from:0,to:rows.count,by:8) {
   await withTaskGroup(of:Void.self) { tasks in
    for p in rows[i..<min(i+8,rows.count)] { tasks.addTask { await self.latency(p) } }
   }
  }
 }
 func latency(_ profile: Profile) async {
  guard let port = NWEndpoint.Port(rawValue:UInt16(clamping:profile.port)), profile.port > 0 else { return }
  let start = Date()
  let ms: Int = await withCheckedContinuation { continuation in
   let queue = DispatchQueue(label:"Qarch.latency"), connection = NWConnection(host:NWEndpoint.Host(profile.host),port:port,using:.tcp)
   final class Completion: @unchecked Sendable { var finished = false }
   let state = Completion() // Access confined to this connection's serial queue.
   @Sendable func finish(_ result: Int) {
    guard !state.finished else { return }; state.finished = true; connection.stateUpdateHandler = nil; connection.cancel(); continuation.resume(returning:result)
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

extension Store {
 private func verifyInternet(port:Int?) async throws {
  var args = ["-q","--silent","--fail","--max-time","10","--output","/dev/null"]
  if let port { args += ["--noproxy","","--proxy","socks5h://127.0.0.1:"+String(port)] }
  else { args += ["--noproxy","*"] }
  do { _ = try await command("/usr/bin/curl",args+["https://www.apple.com/library/test/success.html"]) }
  catch { throw QarchError(port == nil ? "HTTPS through the VPN failed. Check DNS and routing." : "The selected server could not reach the HTTPS test page.") }
 }
 private func record(_ current:Traffic?) {
  defer { sample = current; sampledAt = ProcessInfo.processInfo.systemUptime }
  guard let current else {
   if active != nil && !busy { busy = true; Task { await disconnect(); error = "VPN interface lost"; busy = false } }
   return
  }
  guard let old = sample else { return }
  let elapsed = max(0.01,ProcessInfo.processInfo.systemUptime-sampledAt)
  func rate(_ bytes:UInt32) -> String {
   ByteCountFormatter.string(fromByteCount:Int64(Double(bytes)/elapsed),countStyle:.binary)+"/s"
  }
  history.append((Double(current.down &- old.down)/elapsed,Double(current.up &- old.up)/elapsed))
  if history.count > 60 { history.removeFirst() }
  downloadRate = rate(current.down &- old.down); uploadRate = rate(current.up &- old.up)
 }
}
