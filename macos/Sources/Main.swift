import AppKit
import SwiftUI

@MainActor final class ApplicationDelegate: NSObject, NSApplicationDelegate {
 let store = Store(); var window: NSWindow?; private var quitting = false
 func applicationDidFinishLaunching(_ notification: Notification) {
  if let identifier = Bundle.main.bundleIdentifier,
   let existing = NSRunningApplication.runningApplications(withBundleIdentifier:identifier).first(where:{$0.processIdentifier != ProcessInfo.processInfo.processIdentifier}) {
   existing.activate(options:[.activateIgnoringOtherApps]); NSApp.terminate(nil); return
  }
  let window = NSWindow(contentRect:NSRect(x:0,y:0,width:420,height:760),styleMask:[.titled,.closable,.miniaturizable,.fullSizeContentView],backing:.buffered,defer:false)
  window.title = "Qarch"; window.titleVisibility = .hidden; window.titlebarAppearsTransparent = true
  window.isMovableByWindowBackground = true; window.collectionBehavior = [.fullScreenNone]
  for button in [NSWindow.ButtonType.closeButton,.miniaturizeButton,.zoomButton] { window.standardWindowButton(button)?.isHidden = true }
  window.contentView = NSHostingView(rootView:ContentView(store:store))
  window.setContentSize(NSSize(width:420,height:760)); window.center(); window.makeKeyAndOrderFront(nil)
  self.window = window; NSApp.activate(ignoringOtherApps:true)
 }
 func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
 func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
  if quitting { return .terminateNow }
  quitting = true
  Task { await store.disconnect(); NSApp.reply(toApplicationShouldTerminate:true) }
  return .terminateLater
 }
}

@main enum QarchMain {
 @MainActor static func main() {
  let app = NSApplication.shared
  app.setActivationPolicy(.regular)
  if CommandLine.arguments.count == 3 && CommandLine.arguments[1] == "--snapshot" {
   do { try snapshots(URL(fileURLWithPath:CommandLine.arguments[2],isDirectory:true)) }
   catch { fputs("Snapshot failed: \(error)\n",stderr); exit(1) }
   return
  }
  let delegate = ApplicationDelegate(); app.delegate = delegate
  withExtendedLifetime(delegate) { app.run() }
 }
 @MainActor static func snapshots(_ directory: URL) throws {
  try FileManager.default.createDirectory(at:directory,withIntermediateDirectories:true)
  let store = Store(preview:true)
  store.saved.preferences.autoUpdates = false
  try store.add("vless://00000000-0000-4000-8000-000000000001@example.com:443?security=tls&type=tcp#Demo%20server")
  let window = NSWindow(contentRect:NSRect(x:0,y:0,width:420,height:760),styleMask:[.borderless],backing:.buffered,defer:false)
  for theme in ["dark","light"] {
   store.saved.preferences.dark = theme == "dark"
   for index in 0..<5 {
    let host = NSHostingView(rootView:ContentView(store:store,tab:index))
    host.frame = NSRect(x:0,y:0,width:420,height:760); window.contentView = host
    window.makeKeyAndOrderFront(nil); host.layoutSubtreeIfNeeded()
    RunLoop.current.run(until:Date().addingTimeInterval(0.5))
    guard let bitmap = host.bitmapImageRepForCachingDisplay(in:host.bounds) else { throw QarchError("No bitmap context") }
    host.cacheDisplay(in:host.bounds,to:bitmap)
    guard let png = bitmap.representation(using:.png,properties:[:]) else { throw QarchError("PNG encoding failed") }
    try png.write(to:directory.appendingPathComponent("macOS-"+theme+"-"+String(index)+".png"))
   }
  }
  window.orderOut(nil)
 }
}
