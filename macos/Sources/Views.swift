import SwiftUI
import AppKit

let qBlue = Color(red:0,green:0.54,blue:1)
let qNavy = Color(red:0.078,green:0.09,blue:0.208)
struct Symbol: View {
 var asset: String; var fallback: String
 var body: some View {
  Group {
   if let image = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent("iconsax/"+asset+".svg")) {
    Image(nsImage:image).resizable().renderingMode(.template)
   } else { Image(systemName:fallback).resizable().scaledToFit() }
  }.frame(width:21,height:21)
 }
}
struct ContentView: View {
 @ObservedObject var store: Store
 init(store: Store, tab: Int = 0) { self.store = store; _tab = State(initialValue: tab) }
 @State private var tab = 0; @State private var search = ""; @State private var searching = false
 @State private var importing = false; @State private var importText = ""
 @State private var addingSubscription = false; @State private var subscriptionURL = ""
 @State private var subscriptionName = ""; @State private var confirmingImport = false
 @State private var revealingBackup = false
 @Environment(\.accessibilityReduceMotion) private var reduceMotion
 private let titles = ["Connect","Profiles","Activity","Network","Settings"]
 private let icons = ["global","category","document-text","routing","setting-2"]
 private let fallbacks = ["power","square.stack","chart.bar.xaxis","network","gearshape"]
 var body: some View {
  VStack(spacing:0) {
   HStack(spacing:14) {
    Text("Qarch").font(.system(size:15,weight:.semibold)).foregroundStyle(.secondary)
    Spacer()
    Button { NSApp.keyWindow?.miniaturize(nil) } label: { Image(systemName:"minus").frame(width:24,height:22) }.help("Minimize")
    Button { NSApp.terminate(nil) } label: { Image(systemName:"xmark").frame(width:24,height:22) }.help("Quit Qarch")
   }.buttonStyle(.plain).padding(.horizontal,20).frame(height:34)
    .background(WindowDragArea())
   if let url = store.updateURL {
    Button { NSWorkspace.shared.open(url) } label: { Label("A new Qarch update is available",systemImage:"arrow.down.circle").font(.caption).frame(maxWidth:.infinity).padding(8) }.buttonStyle(.plain).foregroundStyle(qBlue)
   }
   if store.recovery {
    Button("Restore system proxy") { Task { await store.recover() } }.buttonStyle(.bordered).padding(8)
   }
   Group {
    switch tab {
    case 0: dashboard
    case 1: profiles
    case 2: activity
    case 3: network
    default: settings
    }
   }.frame(maxWidth:.infinity,maxHeight:.infinity)
   VStack(spacing:0) {
    Rectangle().fill(.primary.opacity(0.08)).frame(height:1)
    HStack(spacing:0) {
     ForEach(0..<5,id:\.self) { index in
      Button { withAnimation(reduceMotion ? nil : .easeInOut(duration:0.18)) { tab = index } } label: {
       VStack(spacing:4) {
        Symbol(asset:icons[index],fallback:fallbacks[index])
        Text(titles[index]).font(.system(size:9,weight:.medium))
        Capsule().fill(tab == index ? qBlue : .clear).frame(width:16,height:2)
       }.foregroundStyle(tab == index ? qBlue : Color.secondary).frame(maxWidth:.infinity).frame(height:48)
      }.buttonStyle(.plain).accessibilityLabel(titles[index])
     }
    }.padding(.top,5).padding(.bottom,3)
   }.background(.ultraThinMaterial)
  }.background(store.saved.preferences.dark ? qNavy : Color(nsColor:.windowBackgroundColor))
   .preferredColorScheme(store.saved.preferences.dark ? .dark : .light)
   .tint(qBlue).frame(width:420,height:760)
   .alert("Qarch",isPresented:Binding(get:{store.error != nil},set:{if !$0 { store.error = nil }})) { Button("OK") { store.error = nil } } message: { Text(store.error ?? "") }
   .sheet(isPresented:$importing) { importSheet }
   .sheet(isPresented:$addingSubscription) { subscriptionSheet }
   .task {
    if store.saved.preferences.autoUpdates { await store.checkUpdates() }
    while !Task.isCancelled {
     try? await Task.sleep(nanoseconds:3_600_000_000_000)
     if store.saved.preferences.autoUpdates && !Task.isCancelled { await store.checkUpdates() }
    }
   }
 }
 private var dashboard: some View {
  VStack(spacing:16) {
   HStack {
    if let logo = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent("qarch_brand.svg")) { Image(nsImage:logo).resizable().frame(width:32,height:32) }
    Text("Qarch").font(.system(size:24,weight:.semibold)); Spacer()
    Text("macOS Preview").font(.caption2).foregroundStyle(.secondary)
   }.padding(.top,16)
   Spacer(minLength:2)
   TimelineView(.periodic(from:.now,by:1)) { context in
    let total = Int(store.connectedAt.map { context.date.timeIntervalSince($0) } ?? 0)
    Text(String(format:"%02d:%02d:%02d",total/3600,(total/60)%60,total%60)).font(.system(size:44,weight:.light,design:.rounded)).monospacedDigit()
   }
   Text(store.busy ? "Connecting…" : (store.active == nil ? "Ready when you are" : "Connected securely")).font(.subheadline).foregroundStyle(.secondary)
   Button {
    if let id = store.active ?? store.saved.selected ?? store.saved.profiles.first?.id { Task { await store.toggle(id) } }
    else { tab = 1; importing = true }
   } label: {
    ZStack {
     Circle().stroke(store.active == nil ? Color.primary.opacity(0.8) : qBlue,lineWidth:2).frame(width:122,height:122)
     if store.busy { ProgressView().controlSize(.large) }
     else { Image(systemName:"power").font(.system(size:48,weight:.ultraLight)).foregroundStyle(store.active == nil ? Color.primary : qBlue) }
    }.frame(height:142).contentShape(Circle())
   }.buttonStyle(.plain).disabled(store.busy).accessibilityLabel(store.active == nil ? "Connect" : "Disconnect")
   HStack(spacing:10) {
    Label("Local proxy",systemImage:"network").frame(maxWidth:.infinity)
    Label("127.0.0.1:"+String(store.saved.preferences.port),systemImage:"arrow.left.arrow.right").frame(maxWidth:.infinity)
   }.font(.system(size:11,weight:.medium)).padding(12).background(.primary.opacity(0.04),in:RoundedRectangle(cornerRadius:14))
   if let profile = store.saved.profiles.first(where:{$0.id == (store.active ?? store.saved.selected)}) {
    profileRow(profile)
   } else {
    Button { tab = 1; importing = true } label: { Label("Add your first server",systemImage:"plus").frame(maxWidth:.infinity).padding(18) }.buttonStyle(.bordered)
   }
   Spacer(minLength:0)
   if let globe = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent("qarch_globe.svg")) {
    Image(nsImage:globe).resizable().scaledToFill().frame(height:130,alignment:.top).clipped().padding(.horizontal,-22).padding(.bottom,-16).accessibilityHidden(true)
   } else { Image(systemName:"globe.europe.africa").font(.system(size:100,weight:.ultraLight)).foregroundStyle(qBlue.opacity(0.4)).frame(height:130) }
  }.padding(.horizontal,22).padding(.bottom,16)
 }
 private var profiles: some View {
  VStack(spacing:12) {
   HStack {
    Text("Profiles").font(.title2.bold()); Text(String(store.saved.profiles.count)).font(.title3).foregroundStyle(.secondary); Spacer()
    Button { searching.toggle(); if !searching { search = "" } } label: { Image(systemName:"magnifyingglass") }.help("Search")
    Button { importing = true } label: { Image(systemName:"plus") }.help("Import profiles")
   }.buttonStyle(.plain)
   if searching { TextField("Search profiles",text:$search).textFieldStyle(.roundedBorder) }
   if store.saved.profiles.isEmpty {
    VStack(spacing:16) { Image(systemName:"square.stack.3d.up").font(.system(size:42,weight:.ultraLight)); Text("Your servers, in one place").font(.headline); Text("Import a share link, subscription or sing-box outbound.").foregroundStyle(.secondary).multilineTextAlignment(.center); Button("Import profiles") { importing = true }.buttonStyle(.borderedProminent) }.frame(maxWidth:.infinity,maxHeight:.infinity)
   } else {
    ScrollView { LazyVStack(spacing:10) {
     ForEach(store.saved.profiles.filter { search.isEmpty || $0.name.localizedCaseInsensitiveContains(search) || $0.host.localizedCaseInsensitiveContains(search) }) { profile in profileRow(profile) }
    }.padding(.vertical,2) }
   }
  }.padding(20)
 }
 private func profileRow(_ profile: Profile) -> some View {
  Button { Task { await store.toggle(profile.id) } } label: {
   HStack(spacing:12) {
    ZStack {
     Circle().stroke(store.active == profile.id ? qBlue : Color.primary.opacity(0.1),lineWidth:store.active == profile.id ? 2:1).frame(width:40,height:40)
     Image(systemName:store.active == profile.id ? "checkmark" : "globe").foregroundStyle(store.active == profile.id ? qBlue : Color.secondary)
    }
    VStack(alignment:.leading,spacing:5) {
     Text(profile.name).font(.system(size:13,weight:.semibold)).lineLimit(1)
     Text(profile.supported ? profile.proto.uppercased() : "Requires Xray").font(.system(size:10,weight:.medium)).foregroundStyle(profile.supported ? Color.secondary : .orange)
    }
    Spacer(minLength:4)
    if let latency = profile.latency {
     Text(latency < 0 ? "—" : String(latency)+" ms").font(.system(size:12,weight:.medium)).monospacedDigit().foregroundStyle(latency < 0 || latency >= 1000 ? .red : (latency >= 500 ? .yellow : .green))
    }
   }.padding(14).frame(maxWidth:.infinity).background(.primary.opacity(0.04),in:RoundedRectangle(cornerRadius:20))
  }.buttonStyle(.plain).disabled(store.busy)
   .contextMenu {
    Button("Copy share link") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(profile.link,forType:.string) }
    Button("Copy outbound JSON") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(profile.outbound,forType:.string) }
    Button("Test TCP latency") { Task { await store.latency(profile) } }
    Divider()
    Button("Delete",role:.destructive) { Task { await store.remove(profile) } }
   }
 }
 private var activity: some View {
  VStack(alignment:.leading,spacing:16) {
   HStack { Text("Activity").font(.title2.bold()); Spacer(); Button("Clear") { store.events = [] } }
   Label(store.active == nil ? "Core stopped" : "QarchCore running",systemImage:store.active == nil ? "circle" : "checkmark.circle.fill").foregroundStyle(store.active == nil ? Color.secondary : qBlue)
   Text("Connection events stay on this Mac. No server credentials are written to this log.").font(.caption).foregroundStyle(.secondary)
   ScrollView { VStack(alignment:.leading,spacing:10) { ForEach(Array(store.events.enumerated()),id:\.offset) { _, event in Text(event).font(.system(size:11,design:.monospaced)).textSelection(.enabled).frame(maxWidth:.infinity,alignment:.leading) } } }
  }.padding(20)
 }
 private var network: some View {
  ScrollView {
   VStack(alignment:.leading,spacing:18) {
    Text("Network").font(.title2.bold())
    section("Local proxy") {
     TextField("Port",value:$store.saved.preferences.port,format:.number)
     Toggle("Set macOS system proxy on connect",isOn:$store.saved.preferences.systemProxy)
     Text("macOS asks permission to change network settings. Existing proxy settings are restored on disconnect.").font(.caption).foregroundStyle(.secondary)
    }
    section("Direct routing") {
     Toggle("Bypass private networks",isOn:$store.saved.preferences.bypassLAN)
     Text("Domains").font(.caption).foregroundStyle(.secondary)
     TextEditor(text:$store.saved.preferences.bypassDomains).font(.system(size:12,design:.monospaced)).frame(height:65)
     Text("IP addresses and CIDR ranges").font(.caption).foregroundStyle(.secondary)
     TextEditor(text:$store.saved.preferences.bypassIPs).font(.system(size:12,design:.monospaced)).frame(height:65)
     Text("One entry per line. Changes apply on the next connection. DNS uses the macOS resolver in this preview.").font(.caption).foregroundStyle(.secondary)
    }
    section("Tunnel mode") {
     Label("TUN is available in the command-line core",systemImage:"terminal")
     Text("The app preview uses local/system proxy mode. Automatic TUN requires a privileged macOS helper and is not enabled here.").font(.caption).foregroundStyle(.secondary)
    }
   }.padding(20)
  }.disabled(store.active != nil || store.busy)
 }
 private var settings: some View {
  ScrollView {
   VStack(alignment:.leading,spacing:18) {
    Text("Settings").font(.title2.bold())
    section("Appearance & updates") {
     Toggle("Dark appearance",isOn:$store.saved.preferences.dark)
     Toggle("Check for updates automatically",isOn:$store.saved.preferences.autoUpdates)
     Button("Check GitHub for updates") { Task { await store.checkUpdates() } }
     Text("Qarch "+Store.version+" · macOS 13+").font(.caption).foregroundStyle(.secondary)
    }
    section("Subscriptions") {
     ForEach(store.saved.subscriptions) { subscription in
      HStack { VStack(alignment:.leading) { Text(subscription.name).lineLimit(1); if let date = subscription.updated { Text(date,style:.date).font(.caption).foregroundStyle(.secondary) } }; Spacer(); Button("Refresh") { Task { await store.refresh(subscription) } } }
     }
     Button("Add subscription") { addingSubscription = true }
    }
    section("Data & recovery") {
     Button("Export backup…") { exportBackup() }
     Button("Import backup…") { importBackup() }.disabled(store.active != nil || store.busy)
     Button("Restore system proxy") { Task { await store.recover() } }
     Text("Backups contain server credentials. Store them privately.").font(.caption).foregroundStyle(.secondary)
    }
    Text("Native macOS preview · sing-box 1.14.12\nWindows-only WFP and Wi-Fi sharing are not available on macOS.").font(.caption).foregroundStyle(.secondary)
   }.padding(20)
  }
 }
 private func section<Content:View>(_ title: String,@ViewBuilder content: () -> Content) -> some View {
  VStack(alignment:.leading,spacing:12) { Text(title).font(.system(size:13,weight:.semibold)); content() }.frame(maxWidth:.infinity,alignment:.leading).padding(16).background(.primary.opacity(0.04),in:RoundedRectangle(cornerRadius:18))
 }
 private var importSheet: some View {
  VStack(alignment:.leading,spacing:16) {
   Text("Import profiles").font(.title2.bold())
   Text("Paste share links, a Base64 subscription, WireGuard configuration or sing-box JSON.").foregroundStyle(.secondary)
   TextEditor(text:$importText).font(.system(size:12,design:.monospaced)).frame(height:220)
   HStack { Button("Paste") { importText = NSPasteboard.general.string(forType:.string) ?? "" }; Spacer(); Button("Cancel") { importing = false }; Button("Import") { do { try store.add(importText); importText = ""; importing = false } catch { store.error = error.localizedDescription } }.buttonStyle(.borderedProminent).disabled(importText.trimmingCharacters(in:.whitespacesAndNewlines).isEmpty) }
  }.padding(24).frame(width:360)
 }
 private var subscriptionSheet: some View {
  VStack(alignment:.leading,spacing:16) {
   Text("Add subscription").font(.title2.bold())
   TextField("Name",text:$subscriptionName); TextField("HTTPS subscription URL",text:$subscriptionURL)
   HStack { Button("Cancel") { addingSubscription = false }; Spacer(); Button("Add") {
    guard let url = URL(string:subscriptionURL), url.scheme == "https", url.host != nil else { store.error = "Enter a valid HTTPS URL"; return }
    let subscription = Subscription(name:subscriptionName.isEmpty ? "Subscription":subscriptionName,url:subscriptionURL)
    store.saved.subscriptions.append(subscription); addingSubscription = false; subscriptionName = ""; subscriptionURL = ""
    Task { await store.refresh(subscription) }
   }.buttonStyle(.borderedProminent) }
  }.textFieldStyle(.roundedBorder).padding(24).frame(width:360)
 }
 private func exportBackup() {
  let panel = NSSavePanel(); panel.nameFieldStringValue = "Qarch-backup.json"; panel.canCreateDirectories = true
  if panel.runModal() == .OK, let url = panel.url {
   do { try JSONEncoder().encode(store.saved).write(to:url,options:.atomic); try FileManager.default.setAttributes([.posixPermissions:0o600],ofItemAtPath:url.path) } catch { store.error = "Backup could not be saved" }
  }
 }
 private func importBackup() {
  let panel = NSOpenPanel(); panel.allowsMultipleSelection = false; panel.canChooseDirectories = false
  if panel.runModal() == .OK, let url = panel.url {
   do {
    let data = try Data(contentsOf:url); guard data.count <= 8*1024*1024 else { throw QarchError("Backup exceeds 8 MB") }
    store.saved = try JSONDecoder().decode(SavedState.self,from:data)
   } catch { store.error = "Backup could not be read" }
  }
 }
}
struct WindowDragArea: NSViewRepresentable {
 class DragView: NSView { override var mouseDownCanMoveWindow: Bool { true } }
 func makeNSView(context:Context) -> NSView { DragView() }
 func updateNSView(_ nsView:NSView,context:Context) {}
}
