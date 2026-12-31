import Foundation
import Darwin

// Only a fixed loopback relay runs elevated. Imported profiles stay in the user process.
enum TunnelConfig {
 static let address = "172.29.10.1"
 static func make(port: Int, quad9:Bool = false, interface:String = "", direct:String = "", blocked:String = "") throws -> Data {
  guard (1024...65535).contains(port) else { throw QarchError("Invalid relay port") }
  func names(_ input:String) -> [String] {
   input.components(separatedBy:.newlines).map { $0.trimmingCharacters(in:.whitespaces) }.filter { !$0.isEmpty }
  }
  let deny = names(blocked), bypass = names(direct)
  guard direct.utf8.count + blocked.utf8.count <= 8192 else { throw QarchError("App list too long") }
  var rules:[[String:Any]] = []
  if !deny.isEmpty { rules.append(["process_name":deny,"action":"reject"]) }
  rules.append(["port":53,"action":"hijack-dns"])
  var outputs:[[String:Any]] = [["type":"socks","tag":"relay","server":"127.0.0.1","server_port":port,"version":"5"]]
  if !bypass.isEmpty {
   guard !interface.isEmpty, !interface.hasPrefix("utun"), if_nametoindex(interface) != 0 else { throw QarchError("No valid bypass interface") }
   rules.append(["process_name":bypass,"action":"route","outbound":"bypass"])
   outputs.append(["type":"direct","tag":"bypass","bind_interface":interface])
  }
  let config: [String:Any] = [
   "log":["disabled":true],
   "dns":["servers":[["type":"https","tag":"remote","server":quad9 ? "9.9.9.9" : "1.1.1.1","detour":"relay"]],"final":"remote"],
   "inbounds":[["type":"tun","tag":"vpn","address":[address+"/30","fdfe:dcba:9876::1/126"],
                "mtu":1400,"auto_route":true,"stack":"system","dns_mode":"hijack"]],
   "outbounds":outputs,
   "route":["rules":rules,"final":"relay"]
  ]
  return try JSONSerialization.data(withJSONObject:config,options:.sortedKeys)
 }
 static func route(_ address:String) async throws -> String {
  let output = try await command("/sbin/route",["-n","get",address.contains(":") ? "-inet6" : "-inet",address])
  for line in output.split(separator:"\n") {
   let fields = line.split(whereSeparator: { $0.isWhitespace })
   if fields.count == 2 && fields[0] == "interface:" { return String(fields[1]) }
  }
  throw QarchError("No active internet route")
 }
 static func quote(_ s:String) -> String { "'" + s.replacingOccurrences(of:"'",with:"'\\''") + "'" }
 static func launch(core:String, digest:String, data:Data, id:String, parent:Int32, relay:Int32) throws -> String {
  guard digest.count == 64, digest.allSatisfy({$0.isHexDigit}), UUID(uuidString:id) != nil, parent > 1, relay > 1 else { throw QarchError("Invalid tunnel helper identity") }
  let supervisor = """
  set -eu
  umask 077
  cd /private/tmp
  dir=qarch-vpn-\(id)
  /bin/mkdir "$dir" || exit 1
  child=''
  cleanup() {
    if [ -n "$child" ]; then kill -TERM "$child" 2>/dev/null || true; wait "$child" || true; fi
    /bin/rm -f "$dir/core" "$dir/config" "$dir/status"
    /bin/rmdir "$dir/active" 2>/dev/null || true
    /bin/rmdir "$dir"
  }
  trap cleanup EXIT
  trap 'exit 1' HUP INT TERM
  /bin/cat < \(quote(core)) > "$dir/core"
  hash=$(/usr/bin/shasum -a 256 "$dir/core" | /usr/bin/awk '{print $1}')
  [ "$hash" = '\(digest)' ] || exit 2
  /bin/chmod 700 "$dir/core"
  /bin/echo '\(data.base64EncodedString())' | /usr/bin/base64 -D > "$dir/config"
  /bin/chmod 711 "$dir"
  live=qarch-live-\(id)
  alive() { [ -d "$live" ] && kill -0 \(parent); }
  while alive; do
    if [ ! -L "$live/request" ]; then /bin/sleep 0.4; continue; fi
    /bin/mkdir "$dir/active"
    pid=$(/usr/bin/readlink "$live/request" || true)
    case "$pid" in
      ''|*[!0-9]*|???????????*) ;;
      *) if [ "$pid" -gt 1 ] && kill -0 "$pid"; then
        "$dir/core" run --config "$dir/config" > "$dir/status" &
        child=$!
        while alive && [ -L "$live/request" ] && kill -0 "$pid" && kill -0 "$child"; do /bin/sleep 0.3; done
        if [ -L "$live/request" ]; then exit 4; fi
        kill -TERM "$child" 2>/dev/null || true
        wait "$child" || true
        child=''
      fi ;;
    esac
    /bin/rmdir "$dir/active"
  done
  """
  let script = "cd / || exit 1; /bin/sh -c " + quote(supervisor) + " </dev/null >/dev/null 2>&1 &"
  let literal = script.replacingOccurrences(of:"\\",with:"\\\\").replacingOccurrences(of:"\"",with:"\\\"").replacingOccurrences(of:"\n",with:"\\n")
  return "do shell script \"" + literal + "\" with administrator privileges"
 }
}

struct Traffic {
 let name:String
 let down, up:UInt32
 static func current() -> Traffic? {
  var head:UnsafeMutablePointer<ifaddrs>?
  guard getifaddrs(&head) == 0, let first = head else { return nil }
  defer { freeifaddrs(first) }
  var target:String?
  var counters:[String:Traffic] = [:]
  for item in sequence(first:first,next:{$0.pointee.ifa_next}) {
   let entry = item.pointee
   guard let addr = entry.ifa_addr else { continue }
   let name = String(cString:entry.ifa_name)
   guard name.hasPrefix("utun") else { continue }
   if Int32(addr.pointee.sa_family) == AF_INET {
    let ip = addr.withMemoryRebound(to:sockaddr_in.self,capacity:1) { $0.pointee.sin_addr.s_addr }
    if ip == inet_addr(TunnelConfig.address) { target = name }
   } else if Int32(addr.pointee.sa_family) == AF_LINK, let ptr = entry.ifa_data {
    let stats = ptr.assumingMemoryBound(to:if_data.self).pointee
    counters[name] = Traffic(name:name,down:stats.ifi_ibytes,up:stats.ifi_obytes)
   }
  }
  return target.flatMap { counters[$0] }
 }
}

@MainActor final class Tunnel {
 private var session:String?
 private var authorized:(id:String, config:Data)?
 private func active(_ id:String) -> Bool {
  files.fileExists(atPath:"/private/tmp/qarch-vpn-"+id+"/active")
 }
 func releaseAuthorization() {
  if let id = authorized?.id { try? files.removeItem(atPath:marker(id)) }
  authorized = nil
 }
 private var monitor:Task<Void,Never>?
 private let files = FileManager.default
 private func marker(_ id:String) -> String { "/private/tmp/qarch-live-"+id }
 private func running(_ id:String) -> Bool { files.fileExists(atPath:"/private/tmp/qarch-vpn-"+id) }
 func start(core:URL, port:Int, quad9:Bool, interface:String, direct:String, blocked:String, relay:Int32, update:@escaping (Traffic?) -> Void) async throws {
  guard session == nil, Traffic.current() == nil else { throw QarchError("A tunnel already uses the Qarch address") }
  let data = try TunnelConfig.make(port:port,quad9:quad9,interface:interface,direct:direct,blocked:blocked)
  _ = try await command(core.path,["check","--config","/dev/stdin"],input:data)
  guard relay > 1 else { throw QarchError("Invalid relay") }
  let id:String
  if let previous = authorized, previous.config == data, running(previous.id), !active(previous.id) {
   id = previous.id
  } else {
   releaseAuthorization()
   id = UUID().uuidString
   let digest = Bundle.main.object(forInfoDictionaryKey:"QarchCoreSHA256") as? String ?? ""
  let script = try TunnelConfig.launch(core:core.path,digest:digest,data:data,id:id,parent:getpid(),relay:relay)
  try files.createDirectory(atPath:marker(id),withIntermediateDirectories:false,attributes:[.posixPermissions:0o700])
   authorized = (id,data)
   session = id
   do { _ = try await command("/usr/bin/osascript",["-"],input:Data(script.utf8)) }
   catch {
    releaseAuthorization()
    throw QarchError("macOS did not authorize VPN setup. Approve the administrator prompt to use TUN.")
   }
   guard session == id else { releaseAuthorization(); throw CancellationError() }
  }
  session = id
  try files.createSymbolicLink(atPath:marker(id)+"/request",withDestinationPath:String(relay))
  for _ in 0..<60 {
   guard session == id else { throw CancellationError() }
   try await Task.sleep(nanoseconds:200_000_000)
   if active(id), let traffic = Traffic.current(),
      (try? await TunnelConfig.route("1.1.1.1")) == traffic.name,
      (try? await TunnelConfig.route("2001:4860:4860::8888")) == traffic.name {
    guard session == id else { throw CancellationError() }
    update(traffic)
    monitor = Task { [weak self] in
     var ticks = 0
     while !Task.isCancelled {
      try? await Task.sleep(nanoseconds:1_000_000_000)
      guard let self, self.session == id else { return }
      guard self.active(id), let sample = Traffic.current(), sample.name == traffic.name else { update(nil); return }
      ticks += 1
      if ticks % 10 == 0 {
       let v4 = try? await TunnelConfig.route("1.1.1.1")
       let v6 = try? await TunnelConfig.route("2001:4860:4860::8888")
       guard self.session == id else { return }
       guard v4 == traffic.name, v6 == traffic.name else { update(nil); return }
      }
      update(sample)
     }
    }
    return
   }
  }
  throw QarchError("Could not verify both VPN routes. Disconnect other VPNs and try again.")
 }
 func stop() async {
  monitor?.cancel(); monitor = nil
  guard let id = session else { return }
  session = nil
  do { try files.removeItem(atPath:marker(id)+"/request") }
  catch { releaseAuthorization() }
  for _ in 0..<100 {
   if !active(id) { return }
   try? await Task.sleep(nanoseconds:100_000_000)
  }
 }
}
