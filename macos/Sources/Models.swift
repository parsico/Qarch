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
 static func parse(_ text: String) throws -> [Profile] {
  guard let raw = qm_import(text) else { throw QarchError("Import failed") }
  defer { qm_free(raw) }
  let result = try JSONDecoder().decode(ImportResult.self, from: Data(String(cString: raw).utf8))
  guard !result.profiles.isEmpty else { throw QarchError(result.error ?? "No profiles found") }
  return result.profiles.map { Profile(name:$0.name,host:$0.host,port:$0.port,proto:$0.proto,link:$0.link,outbound:$0.outbound,supported:$0.supported) }
 }
}
struct Subscription: Codable, Identifiable {
 var id = UUID(); var name: String; var url: String; var updated: Date?
}
struct Preferences: Codable {
 var port = 2080; var systemProxy = false; var bypassDomains = ""
 var bypassIPs = ""; var bypassLAN = true; var dark = true; var autoUpdates = true
}
struct SavedState: Codable {
 var profiles: [Profile] = []; var subscriptions: [Subscription] = []
 var preferences = Preferences(); var selected: UUID?
}
struct Configuration {
 static func build(profile: Profile, preferences p: Preferences) throws -> Data {
  guard p.port > 1023 && p.port <= 65535 else { throw QarchError("Proxy port must be between 1024 and 65535") }
  guard profile.supported else { throw QarchError("This profile requires the Xray sidecar, which is not included in the macOS preview") }
  guard var outbound = try JSONSerialization.jsonObject(with: Data(profile.outbound.utf8)) as? [String:Any] else { throw QarchError("Invalid outbound") }
  outbound["tag"] = "proxy"
  var rules: [[String:Any]] = []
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
