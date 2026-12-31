import AppKit
import Darwin

enum DesktopMenu {
 static func configureMenu() {
  let bar = NSMenu()
  func menu(_ title:String) -> NSMenu {
   let item = NSMenuItem(), menu = NSMenu(title:title)
   bar.addItem(item); item.submenu = menu; return menu
  }
  let app = menu("Qarch")
  app.addItem(withTitle:"About Qarch",action:#selector(NSApplication.orderFrontStandardAboutPanel(_:)),keyEquivalent:"")
  app.addItem(withTitle:"Hide Qarch",action:#selector(NSApplication.hide(_:)),keyEquivalent:"h")
  app.addItem(withTitle:"Quit Qarch",action:#selector(NSApplication.terminate(_:)),keyEquivalent:"q")
  let edit = menu("Edit")
  for (title,key,action) in [("Undo","z","undo:"),("Cut","x","cut:"),("Copy","c","copy:"),("Paste","v","paste:"),("Select All","a","selectAll:")] {
   edit.addItem(withTitle:title,action:NSSelectorFromString(action),keyEquivalent:key)
  }
  NSApp.mainMenu = bar
 }
}

enum LAN {
 static var addresses:[String] {
  var head:UnsafeMutablePointer<ifaddrs>?
  guard getifaddrs(&head) == 0, let first = head else { return [] }
  defer { freeifaddrs(first) }
  var result:[String] = []
  for item in sequence(first:first,next:{$0.pointee.ifa_next}) {
   let e = item.pointee
   guard String(cString:e.ifa_name).hasPrefix("en"), let a = e.ifa_addr, Int32(a.pointee.sa_family) == AF_INET else { continue }
   let ip = a.withMemoryRebound(to:sockaddr_in.self,capacity:1) { UInt32(bigEndian:$0.pointee.sin_addr.s_addr) }
   if ip >> 24 == 10 || ip >> 20 == 0xac1 || ip >> 16 == 0xc0a8 {
    result.append([24,16,8,0].map { String((ip >> $0) & 255) }.joined(separator:"."))
   }
  }
  return result
 }
}

struct SocketStats {
 var rows:[String] = []
 var down:UInt64 = 0, up:UInt64 = 0
 init(_ output:String) {
  for line in output.split(whereSeparator: { $0.isNewline }).dropFirst() {
   let values = line.split(separator:",",omittingEmptySubsequences:false)
   guard values.count >= 3 else { continue }
   let name = values[0].trimmingCharacters(in:.whitespaces)
   if name.hasPrefix("tcp") || name.hasPrefix("udp") {
    if !name.contains("<->*") { rows.append(name) }
   } else if let received = UInt64(values[1]), let sent = UInt64(values[2]) {
    down = received; up = sent
   }
  }
 }
}
