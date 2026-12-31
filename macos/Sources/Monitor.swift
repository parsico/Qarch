import Foundation

extension Store {
 func endStats() {
  statsTask?.cancel(); statsTask = nil; sockets = []; sharePassword = nil
 }
 func beginStats() {
  guard let relay = xray.task ?? core.process else { return }
  statsTask = Task { [weak self] in
   var previous:SocketStats?
   var last = ProcessInfo.processInfo.systemUptime
   while !Task.isCancelled && relay.isRunning {
    let output = try? await command("/usr/bin/nettop",["-L","1","-n","-p",String(relay.processIdentifier),"-J","bytes_in,bytes_out"])
    guard let self, !Task.isCancelled, (self.xray.task ?? self.core.process) === relay else { return }
    let current = SocketStats(output ?? "")
    self.sockets = current.rows
    let now = ProcessInfo.processInfo.systemUptime
    if let old = previous, !self.saved.preferences.usesTunnel, now > last {
     let down = Double(current.down - min(current.down,old.down))/(now-last)
     let up = Double(current.up - min(current.up,old.up))/(now-last)
     self.history.append((down,up))
     if self.history.count > 60 { self.history.removeFirst() }
     self.downloadRate = ByteCountFormatter.string(fromByteCount:Int64(down),countStyle:.binary)+"/s"
     self.uploadRate = ByteCountFormatter.string(fromByteCount:Int64(up),countStyle:.binary)+"/s"
    }
    previous = current; last = now
    try? await Task.sleep(nanoseconds:1_000_000_000)
   }
  }
 }
}
