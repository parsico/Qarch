import Foundation
import QarchShared

struct QarchError: LocalizedError {
 let message: String
 var errorDescription: String? { message }
 init(_ message: String) { self.message = message }
}
struct Imported: Decodable {
 var name: String; var host: String; var port: Int; var proto: String
 var link: String; var outbound: String; var supported: Bool
}
struct ImportResult: Decodable { var profiles: [Imported]; var error: String? }
struct Profile: Codable, Identifiable, Equatable {
 var id = UUID(); var name: String; var host: String; var port: Int
 var proto: String; var link: String; var outbound: String; var supported: Bool
 var subscription: UUID?; var latency: Int?
 var usesXray: Bool {
  guard let obj = try? JSONSerialization.jsonObject(with:Data(outbound.utf8)) as? [String:Any],
        let kind = obj["protocol"] as? String else { return false }
  return ["vless","vmess","trojan","shadowsocks"].contains(kind)
 }
 static func normalized(_ raw:String) -> String {
  typealias Obj = [String:Any]
  guard var out = try? JSONSerialization.jsonObject(with:Data(raw.utf8)) as? Obj,
        let settings = out["settings"] as? Obj else { return raw }
  if let srv = (settings["servers"] as? [Obj])?.first { out["settings"] = srv }
  else if var srv = (settings["vnext"] as? [Obj])?.first,
          let user = (srv.removeValue(forKey:"users") as? [Obj])?.first {
   out["settings"] = srv.merging(user) { _,new in new }
  } else { return raw }
  guard let data = try? JSONSerialization.data(withJSONObject:out,options:.sortedKeys) else { return raw }
  return String(decoding:data,as:UTF8.self)
 }
 mutating func upgradeEngine() {
  if usesXray { outbound = Self.normalized(outbound); supported = true; return }
  guard let row = try? Self.parse(link).first, row.usesXray,
        row.host == host, row.port == port, row.proto == proto else { return }
  outbound = row.outbound; supported = true
 }
 static func parse(_ text: String) throws -> [Profile] {
  guard !text.utf8.contains(0), !Feed.matches(text) else { throw QarchError("Expected server configurations, received a subscription URL") }
  guard let raw = qm_import(text) else { throw QarchError("Import failed") }
  defer { qm_free(raw) }
  let result = try JSONDecoder().decode(ImportResult.self, from: Data(String(cString: raw).utf8))
  guard !result.profiles.isEmpty else { throw QarchError(result.error ?? "No profiles found") }
  return result.profiles.map { Profile(name:$0.name,host:$0.host,port:$0.port,proto:$0.proto,link:$0.link,outbound:Self.normalized($0.outbound),supported:$0.supported) }
 }
}
struct Subscription: Codable, Identifiable {
 var id = UUID(); var name: String; var url: String; var updated: Date?
}
struct Preferences: Codable {
 // Missing mode in legacy backups preserves their original proxy behavior.
 var fastest, background, reconnect, viaVPN, remember: Bool?
 var refreshHourly:Bool?
 var approvedProxy:UUID?
 var sharingHost:String?
 var tunnel: Bool?
 var quad9: Bool?
 var directApps: String?
 var blockedApps: String?
 var dnsAddress: String { quad9 == true ? "9.9.9.9" : "1.1.1.1" }
 var usesTunnel: Bool { get { tunnel ?? false } set { tunnel = newValue; if newValue { systemProxy = false } } }
 var modeName: String { usesTunnel ? "TUN VPN" : (systemProxy ? "System proxy" : "Local proxy") }
 var port = 2080; var systemProxy = false; var bypassDomains = ""
 var bypassIPs = ""; var bypassLAN = true; var dark = true; var autoUpdates = true
}
struct SavedState: Codable {
 static func load(_ data:Data) throws -> Self {
  var state = try JSONDecoder().decode(Self.self,from:data)
  for i in state.profiles.indices { state.profiles[i].upgradeEngine() }
  return state
 }
 var profiles: [Profile] = []; var subscriptions: [Subscription] = []
 var preferences = Preferences(tunnel:true); var selected: UUID?
}
struct Configuration {
 static func build(profile: Profile, preferences p: Preferences, interface: String? = nil, sharingPassword:String? = nil, bridge:XrayBridge? = nil) throws -> Data {
  guard p.port > 1023 && p.port <= 65535 else { throw QarchError("Proxy port must be between 1024 and 65535") }
  guard profile.supported else { throw QarchError("Unsupported profile") }
  guard var outbound = try JSONSerialization.jsonObject(with: Data(profile.outbound.utf8)) as? [String:Any] else { throw QarchError("Invalid outbound") }
  if profile.usesXray {
   guard let bridge else { throw QarchError("Xray bridge required") }
   outbound = bridge.relay
  }
  outbound["tag"] = "proxy"
  var rules: [[String:Any]] = []
  if p.usesTunnel { rules.append(["action":"sniff"]) }
  if p.bypassLAN { rules.append(["ip_is_private":true,"action":"route","outbound":"direct"]) }
  let domains = p.bypassDomains.components(separatedBy: .whitespacesAndNewlines).flatMap { $0.split(separator:",").map(String.init) }.filter { !$0.isEmpty }
  let ips = p.bypassIPs.components(separatedBy: .whitespacesAndNewlines).flatMap { $0.split(separator:",").map(String.init) }.filter { !$0.isEmpty }
  if !domains.isEmpty { rules.append(["domain_suffix":domains,"action":"route","outbound":"direct"]) }
  if !ips.isEmpty { rules.append(["ip_cidr":ips,"action":"route","outbound":"direct"]) }
  var root: [String:Any] = [
   "log":["level":"warn","timestamp":true,"disabled":false],
   "dns":["servers":[["type":"local","tag":"local"]],"final":"local"],
   "inbounds":[["type":"mixed","tag":"mixed","listen":"127.0.0.1","listen_port":p.port]],
   "outbounds":[["type":"direct","tag":"direct"]],
   "route":["rules":rules,"final":"proxy","auto_detect_interface":true,"default_domain_resolver":"local"]
  ]
  if p.usesTunnel {
   let allowed = ["vless","vmess","trojan","shadowsocks","hysteria","hysteria2","tuic","anytls","wireguard","socks","http","ssh","naive","shadowtls"]
   guard let kind = outbound["type"] as? String, allowed.contains(kind) else { throw QarchError("Select a remote server profile for VPN mode") }
   guard let interface, !interface.isEmpty else { throw QarchError("No network interface available for VPN") }
   root["route"] = ["rules":rules,"final":"proxy","default_interface":interface,"default_domain_resolver":"bootstrap"]
   root["dns"] = ["servers":[["type":"https","tag":"bootstrap","server":p.dnsAddress,"bind_interface":interface]],"final":"bootstrap"]
  }
  if let host = p.sharingHost, let password = sharingPassword {
   guard LAN.addresses.contains(host), password.count >= 16, p.port < 65535 else { throw QarchError("Choose an available private LAN address and a port below 65535") }
   var listeners = root["inbounds"] as! [[String:Any]]
   listeners.append(["type":"mixed","tag":"lan","listen":host,"listen_port":p.port+1,"users":[["username":"qarch","password":password]]])
   root["inbounds"] = listeners
  }
  if (outbound["type"] as? String) == "wireguard" { root["endpoints"] = [outbound] }
  else { root["outbounds"] = [outbound,["type":"direct","tag":"direct"]] }
  return try JSONSerialization.data(withJSONObject:root,options:[.sortedKeys,.prettyPrinted])
 }
}

enum Disk {
 static let directory = FileManager.default.urls(for:.applicationSupportDirectory,in:.userDomainMask)[0].appendingPathComponent("Qarch",isDirectory:true)
 static func prepare() throws {
  try FileManager.default.createDirectory(at:directory,withIntermediateDirectories:true,attributes:[.posixPermissions:0o700])
  try FileManager.default.setAttributes([.posixPermissions:0o700],ofItemAtPath:directory.path)
 }
 static func write(_ data: Data, to file: String) throws {
  try prepare()
  let url = directory.appendingPathComponent(file)
  try data.write(to:url,options:.atomic)
  try FileManager.default.setAttributes([.posixPermissions:0o600],ofItemAtPath:url.path)
 }
}
