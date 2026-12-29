import Foundation

struct ProxySetting: Codable {
 var service: String; var kind: String; var host: String; var port: Int; var enabled: Bool
}
struct ProxyBackup: Codable { var port: Int; var settings: [ProxySetting] }
actor SystemProxy {
 let backupURL = Disk.directory.appendingPathComponent("proxy-backup.json")
 func hasBackup() -> Bool { FileManager.default.fileExists(atPath:backupURL.path) }
 private func read(_ service: String, _ kind: String) async throws -> ProxySetting {
  let raw = try await command("/usr/sbin/networksetup",["-get"+kind,service])
  var fields: [String:String] = [:]
  for line in raw.components(separatedBy:.newlines) {
   if let colon = line.firstIndex(of:":") { fields[String(line[..<colon])] = line[line.index(after:colon)...].trimmingCharacters(in:.whitespaces) }
  }
  guard let enabled = fields["Enabled"], let port = Int(fields["Port"] ?? "") else { throw QarchError("Could not read existing macOS proxy settings") }
  if fields["Authenticated Proxy Enabled"] == "1" || fields["Authenticated Proxy Enabled"] == "Yes" { throw QarchError("An authenticated system proxy is configured. Use manual local proxy mode to preserve it.") }
  return ProxySetting(service:service,kind:kind,host:fields["Server"] ?? "",port:port,enabled:enabled == "Yes")
 }
 private func quote(_ value: String) -> String { "'" + value.replacingOccurrences(of:"'",with:"'\''") + "'" }
 private func apply(_ settings: [ProxySetting]) async throws {
  var lines = ["set -e"]
  for setting in settings {
   let service = quote(setting.service), kind = setting.kind
   if !setting.host.isEmpty && setting.port > 0 {
    lines.append("/usr/sbin/networksetup -set"+kind+" "+service+" "+quote(setting.host)+" "+String(setting.port))
   }
   lines.append("/usr/sbin/networksetup -set"+kind+"state "+service+" "+(setting.enabled ? "on":"off"))
  }
  // Fixed executable and quoted arguments. The password stays inside the macOS authorization dialog.
  let script = lines.joined(separator:"\n").replacingOccurrences(of:"\\",with:"\\\\").replacingOccurrences(of:"\"",with:"\\\"").replacingOccurrences(of:"\n",with:"\\n")
  let apple = "do shell script \""+script+"\" with administrator privileges"
  _ = try await command("/usr/bin/osascript",["-"],input:Data(apple.utf8))
 }
 func enable(port: Int) async throws {
  guard !hasBackup() else { throw QarchError("Restore the previous proxy session before reconnecting") }
  let raw = try await command("/usr/sbin/networksetup",["-listallnetworkservices"])
  let services = raw.components(separatedBy:.newlines).dropFirst().filter { !$0.isEmpty && !$0.hasPrefix("*") }
  var original: [ProxySetting] = []
  for service in services {
   for kind in ["webproxy","securewebproxy"] { original.append(try await read(service,kind)) }
  }
  guard !original.isEmpty else { throw QarchError("No enabled macOS network services found") }
  try Disk.write(try JSONEncoder().encode(ProxyBackup(port:port,settings:original)),to:"proxy-backup.json")
  let active = original.map { ProxySetting(service:$0.service,kind:$0.kind,host:"127.0.0.1",port:port,enabled:true) }
  do { try await apply(active) } catch {
   // A partially applied change is restored; keep the recovery file if authorization was denied.
   try? await restore()
   throw error
  }
 }
 func restore() async throws {
  guard hasBackup() else { return }
  let backup = try JSONDecoder().decode(ProxyBackup.self,from:Data(contentsOf:backupURL))
  var restore: [ProxySetting] = []
  for setting in backup.settings {
   let current = try await read(setting.service,setting.kind)
   // Do not overwrite a proxy that another app or the user changed in the meantime.
   if current.host == "127.0.0.1" && current.port == backup.port { restore.append(setting) }
  }
  if !restore.isEmpty { try await apply(restore) }
  try FileManager.default.removeItem(at:backupURL)
 }
}
