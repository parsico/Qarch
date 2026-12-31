import Foundation
import Darwin

struct XrayBridge {
 let port:Int
 private let password = UUID().uuidString
 var relay:[String:Any] {
  ["type":"socks","server":"127.0.0.1","server_port":port,"version":"5",
   "username":"qarch","password":password,"bind_interface":"lo0"]
 }
 static func availablePort() throws -> Int {
  let fd = socket(AF_INET,SOCK_STREAM,0)
  guard fd >= 0 else { throw QarchError("Cannot open loopback socket") }
  defer { close(fd) }
  var addr = sockaddr_in()
  var size = socklen_t(MemoryLayout<sockaddr_in>.size)
  addr.sin_len = UInt8(size); addr.sin_family = sa_family_t(AF_INET)
  addr.sin_addr.s_addr = inet_addr("127.0.0.1")
  let ok = withUnsafeMutablePointer(to:&addr) { ptr in
   ptr.withMemoryRebound(to:sockaddr.self,capacity:1) {
    bind(fd,$0,size) == 0 && getsockname(fd,$0,&size) == 0
   }
  }
  guard ok else { throw QarchError("No free Xray port") }
  return Int(UInt16(bigEndian:addr.sin_port))
 }
 func listening() -> Bool {
  let fd = socket(AF_INET,SOCK_STREAM,0)
  guard fd >= 0 else { return false }
  defer { close(fd) }
  var addr = sockaddr_in()
  let size = socklen_t(MemoryLayout<sockaddr_in>.size)
  addr.sin_len = UInt8(size); addr.sin_family = sa_family_t(AF_INET)
  addr.sin_port = UInt16(port).bigEndian; addr.sin_addr.s_addr = inet_addr("127.0.0.1")
  return withUnsafeMutablePointer(to:&addr) { ptr in
   ptr.withMemoryRebound(to:sockaddr.self,capacity:1) { Darwin.connect(fd,$0,size) == 0 }
  }
 }
 func config(_ profile:Profile, interface:String?) throws -> Data {
  typealias Object = [String:Any]
  guard profile.usesXray, var out = try JSONSerialization.jsonObject(with:Data(profile.outbound.utf8)) as? Object,
        var stream = out["streamSettings"] as? Object else { throw QarchError("Invalid Xray profile") }
  if let interface {
   // Resolve before installing the tunnel, so reconnecting does not depend on tunnel DNS.
   var settings = out["settings"] as? Object ?? [:]
   let address = try Self.numeric(profile.host)
   if settings["address"] != nil { settings["address"] = address }

   for key in ["wsSettings","xhttpSettings","httpupgradeSettings"] {
    if var options = stream[key] as? Object, options["host"] == nil, address != profile.host {
     options["host"] = profile.host; stream[key] = options
    }
   }
   out["settings"] = settings
   stream["sockopt"] = ["interface":interface]; out["streamSettings"] = stream
  }
  let inbound:Object = ["listen":"127.0.0.1","port":port,"protocol":"socks",
   "settings":["auth":"password","accounts":[["user":"qarch","pass":password]],"udp":true,"ip":"127.0.0.1"] as Object]
  return try JSONSerialization.data(withJSONObject:["log":["loglevel":"none"],"inbounds":[inbound],"outbounds":[out]] as Object)
 }
 private static func numeric(_ host:String) throws -> String {
  var hints = addrinfo(), result:UnsafeMutablePointer<addrinfo>?
  hints.ai_socktype = SOCK_STREAM
  guard getaddrinfo(host,nil,&hints,&result) == 0, let first = result else { throw QarchError("Cannot resolve Xray server") }
  defer { freeaddrinfo(first) }
  var buf = [CChar](repeating:0,count:Int(NI_MAXHOST))
  guard getnameinfo(first.pointee.ai_addr,first.pointee.ai_addrlen,&buf,socklen_t(buf.count),nil,0,NI_NUMERICHOST) == 0 else { throw QarchError("Invalid Xray server address") }
  return String(cString:buf)
 }
}

@MainActor final class XrayProcess {
 private(set) var task:Process?
 var running:Bool { task?.isRunning == true }
 var onExit:(() -> Void)?
 func start(_ profile:Profile,interface:String?,executable:URL? = nil) async throws -> XrayBridge {
  guard task == nil else { throw QarchError("Xray is already running") }
  let bridge = try XrayBridge(port:XrayBridge.availablePort())
  let data = try await Task.detached { try bridge.config(profile,interface:interface) }.value
  let bin = executable ?? Bundle.main.bundleURL.appendingPathComponent("Contents/Helpers/xray")
  let args = ["run","-format","json","-config","stdin:"]
  do { _ = try await command(bin.path,args+["-test"],input:data) }
  catch { throw QarchError("Xray could not validate this profile. Check the transport and security settings.") }
  let child = Process(), input = Pipe()
  child.executableURL = bin; child.arguments = args
  child.standardInput = input; child.standardOutput = FileHandle.nullDevice; child.standardError = FileHandle.nullDevice
  child.terminationHandler = { [weak self] ended in
   Task { @MainActor in
    guard let self, self.task === ended else { return }
    self.task = nil; self.onExit?()
   }
  }
  try child.run(); task = child
  try input.fileHandleForWriting.write(contentsOf:data); try input.fileHandleForWriting.close()
  for _ in 0..<100 {
   try await Task.sleep(nanoseconds:40_000_000)
   guard running else { break }
   if bridge.listening() { return bridge }
  }
  await stop(); throw QarchError("Xray listener failed to start")
 }
 func stop() async {
  guard let child = task else { return }; task = nil
  if child.isRunning { child.terminate() }
  for _ in 0..<40 where child.isRunning { try? await Task.sleep(nanoseconds:50_000_000) }
  if child.isRunning { kill(child.processIdentifier,SIGKILL) }
 }
}
