import SwiftUI
import AppKit
import UniformTypeIdentifiers
import ServiceManagement

let qBlue = Color(red:0,green:0.54,blue:1)
let qNavy = Color(red:0.078,green:0.09,blue:0.208)
struct Symbol: View {
 var asset: String; var fallback: String
 var body: some View {
  Group {
   if let image = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent((asset == "qarch_brand" ? "" : "iconsax/")+asset+".svg")) {
    Image(nsImage:image).resizable().renderingMode(.template)
   } else { Image(systemName:fallback).resizable().scaledToFit() }
  }.frame(width:21,height:21)
 }
}
struct ContentView: View {
 @ObservedObject var store: Store
 init(store: Store, tab: Int = 0) { self.store = store; _tab = State(initialValue: tab) }
 @State private var tab = 0; @State private var search = ""; @State private var searching = false
 @State private var networkTab = 0; @State private var settingsTab = 0
 @State private var group:UUID?; @State private var replacing:UUID?; @State private var order = 0
 @State private var testing = false; @State private var sheetError:String?; @State private var removal:Subscription?
 @State private var sharing:Profile?
 @State private var atLogin = SMAppService.mainApp.status == .enabled
 @State private var liveTab = 0
 @State private var showPassword = false
 @State private var editing:Profile?
 @State private var editName = ""
 @State private var importing = false; @State private var importText = ""
 @State private var addingSubscription = false; @State private var subscriptionURL = ""
 @State private var subscriptionName = ""; @State private var confirmingImport = false
 @State private var revealingBackup = false
 @Environment(\.accessibilityReduceMotion) private var reduceMotion
 private let titles = ["Connect","Profiles","Activity","Network","Settings"]
 private let icons = ["category","document-text","arrow-swap-horizontal","routing","setting-2"]
 private let fallbacks = ["power","square.stack","chart.bar.xaxis","network","gearshape"]
 var body: some View {
  VStack(spacing:0) {
   HStack(spacing:6) {
    Text(Store.version).font(.caption2).foregroundStyle(.secondary)
    Spacer()
    Button { NSApp.keyWindow?.miniaturize(nil) } label: { Image(systemName:"minus").frame(width:24,height:22) }.buttonStyle(WindowAction()).help("Minimize")
    Button { if store.saved.preferences.background == true { NSApp.hide(nil) } else { NSApp.terminate(nil) } } label: { Image(systemName:"xmark").frame(width:24,height:22) }.buttonStyle(WindowAction(close:true)).help(store.saved.preferences.background == true ? "Hide Qarch" : "Quit Qarch")
   }.buttonStyle(.plain).padding(.horizontal,16).frame(height:32)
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
   }.background(.primary.opacity(0.025))
  }.background(store.saved.preferences.dark ? qNavy : Color(nsColor:.windowBackgroundColor))
   .preferredColorScheme(store.saved.preferences.dark ? .dark : .light)
   .toggleStyle(.switch).tint(qBlue).frame(width:420,height:760).ignoresSafeArea(.container,edges:.top)
   .alert("Qarch",isPresented:Binding(get:{store.error != nil},set:{if !$0 { store.error = nil }})) { Button("OK") { store.error = nil } } message: { Text(store.error ?? "") }
   .alert("Remove subscription and its servers?",isPresented:Binding(get:{removal != nil},set:{if !$0 { removal = nil }}),presenting:removal) { item in
    Button("Remove",role:.destructive) { store.forget(item); group = nil }; Button("Cancel",role:.cancel) {}
   }
   .sheet(item:$editing) { profile in
    VStack(alignment:.leading,spacing:16) {
     Text("Rename server").font(.title2)
     TextField("Server name",text:$editName).inputSurface()
     HStack { Button("Cancel") { editing = nil }; Spacer(); Button("Save") {
      if let i = store.saved.profiles.firstIndex(where:{$0.id == profile.id}) { store.saved.profiles[i].name = Feed.clean(editName) }
      editing = nil
     }.disabled(Feed.clean(editName).isEmpty).keyboardShortcut(.defaultAction) }
    }.padding(24).frame(width:360).buttonStyle(Outline()).background(store.saved.preferences.dark ? qNavy : Color.white)
   }
   .sheet(item:$sharing) { profile in ShareQR(profile:profile) }
   .sheet(isPresented:$importing) { importSheet }
   .sheet(isPresented:$addingSubscription) { subscriptionSheet }
   .task {
    if store.saved.preferences.autoUpdates { await store.checkUpdates() }
    while !Task.isCancelled {
     try? await Task.sleep(nanoseconds:3_600_000_000_000)
     if !Task.isCancelled && store.saved.preferences.refreshHourly == true && (store.saved.preferences.viaVPN != true || store.active != nil) {
      for item in store.saved.subscriptions {
       if Task.isCancelled || store.busy { break }
       guard store.saved.subscriptions.contains(where:{$0.id == item.id}) else { continue }
       await store.refresh(item)
      }
     }
     if store.saved.preferences.autoUpdates && !Task.isCancelled { await store.checkUpdates() }
    }
   }
 }
 private var dashboard: some View {
  VStack(spacing:0) {
   HStack(spacing:10) {
    Symbol(asset:"qarch_brand",fallback:"diamond").foregroundStyle(qBlue)
    Text("Qarch").font(.system(size:18,weight:.medium)); Spacer()
    Button { replacing = store.legacy?.id; addingSubscription = true } label: { Text("Subscription") }.buttonStyle(Outline())
    Button { importing = true } label: { Label("Import",systemImage:"plus") }.buttonStyle(Outline())
   }.frame(height:66)
   VStack(spacing:5) {
    Text("Connection time").font(.system(size:14,weight:.medium)).foregroundStyle(.secondary)
    TimelineView(.periodic(from:.now,by:1)) { context in
     let total = max(0,Int(store.connectedAt.map { context.date.timeIntervalSince($0) } ?? 0))
     Text(String(format:"%02d:%02d:%02d",total/3600,(total/60)%60,total%60)).font(.system(size:50,weight:.medium)).monospacedDigit()
    }
    Text(store.busy ? "Working…" : store.active == nil ? "Disconnected" : "Connected · "+store.saved.preferences.modeName).font(.caption).foregroundStyle(.secondary)
    Button {
     if let old = store.legacy, store.active == nil { replacing = old.id; addingSubscription = true }
     else if let id = store.active ?? store.saved.selected ?? store.saved.profiles.first?.id { Task { await store.toggle(id,automatic:true) } }
     else { importing = true }
    } label: {
     ZStack {
      Circle().fill(qBlue.opacity(0.04)).overlay(Circle().stroke(qBlue.opacity(0.14),lineWidth:2)).frame(width:166,height:166)
      Circle().stroke(lineWidth:3.5).frame(width:144,height:144)
      if store.busy { ProgressView() } else { Image(systemName:"power").font(.system(size:42,weight:.regular)) }
     }.foregroundStyle(store.active == nil ? Color.primary : qBlue).contentShape(Circle())
    }.buttonStyle(.plain).disabled(store.busy).accessibilityLabel(store.active == nil ? "Connect" : "Disconnect")
   }.frame(maxHeight:.infinity).background {
    if let map = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent("qarch_world.svg")) {
     Image(nsImage:map).resizable().scaledToFit().frame(width:370).opacity(0.10).offset(y:-40)
    }
   }
   if let old = store.legacy, store.active == nil {
    HStack {
     VStack(alignment:.leading,spacing:5) {
      Text("Only an HTTPS proxy was saved").fontWeight(.medium)
      Button("Keep as proxy") { store.saved.preferences.approvedProxy = old.id }.buttonStyle(.link)
     }; Spacer()
     Button("Load subscription") { replacing = old.id; addingSubscription = true }.buttonStyle(Outline())
    }.padding(.horizontal,14).frame(height:66).background(card,in:RoundedRectangle(cornerRadius:22))
   } else if let profile = store.saved.profiles.first(where:{$0.id == (store.active ?? store.saved.selected)}) { profileRow(profile,home:true) }
   else { Button { importing = true } label: { Label("Add your first server",systemImage:"plus").frame(maxWidth:.infinity).frame(height:66).background(card,in:RoundedRectangle(cornerRadius:22)) }.buttonStyle(.plain) }
   modes.padding(.vertical,14)
   HStack {
    rate("Download",store.downloadRate,"arrow.down")
    Divider().frame(height:44)
    rate("Upload",store.uploadRate,"arrow.up")
   }.frame(height:50)
   if let globe = NSImage(contentsOf:Bundle.main.resourceURL!.appendingPathComponent("qarch_globe.svg")) {
    Image(nsImage:globe).resizable().frame(width:418,height:418).frame(width:388,height:114,alignment:.top).clipped().accessibilityHidden(true)
   }
  }.padding(.horizontal,16)
 }
 private func rate(_ title:String,_ value:String,_ icon:String) -> some View {
  HStack { Image(systemName:icon); VStack(alignment:.leading,spacing:3) {
   Text(title).font(.caption).foregroundStyle(.secondary)
   Text(store.active == nil ? "0 B/s" : value).font(.system(size:22,weight:.medium)).lineLimit(1).minimumScaleFactor(0.55)
  }; Spacer() }.padding(.leading,10).frame(maxWidth:.infinity)
 }

 private var card:Color { store.saved.preferences.dark ? Color(red:0.135,green:0.16,blue:0.304) : Color.white }
 private func heading(_ index:Int,_ description:String) -> some View {
  HStack(spacing:16) { Symbol(asset:icons[index],fallback:fallbacks[index]); VStack(alignment:.leading,spacing:6) {
   Text(titles[index]).font(.system(size:22,weight:.medium)); Text(description).font(.system(size:12)).foregroundStyle(.secondary)
  }; Spacer() }.frame(height:58)
 }
 private var visible:[Profile] {
  let rows = store.saved.profiles.filter { (group == nil || $0.subscription == group) && (search.isEmpty || $0.name.localizedCaseInsensitiveContains(search) || $0.host.localizedCaseInsensitiveContains(search) || $0.proto.localizedCaseInsensitiveContains(search)) }
  if order == 1 { return rows.sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending } }
  if order == 2 { return rows.sorted { score($0) < score($1) } }
  return rows
 }
 private func score(_ p:Profile) -> Int { (p.latency ?? -1) > 0 ? p.latency! : Int.max }
 private var groups:[Subscription] { store.saved.subscriptions.filter { group == nil || $0.id == group } }
 private var profiles: some View {
  let rows = visible
  return VStack(spacing:12) {
   HStack { heading(1,"Your servers, neatly organised."); Button { searching.toggle(); search = "" } label: { Image(systemName:"magnifyingglass") }.buttonStyle(.plain) }
   if searching { TextField("Search profiles",text:$search).inputSurface() }
   HStack {
    Button { replacing = store.legacy?.id; addingSubscription = true } label: { Label("Subscription",systemImage:"folder.badge.plus").frame(maxWidth:.infinity) }
    Button { importing = true } label: { Label("Add server",systemImage:"plus").frame(maxWidth:.infinity) }
   }.buttonStyle(Outline())
   ChoiceList<UUID?>(title:"Group",selection:$group,items:[(nil,"All servers")] + store.saved.subscriptions.map { (Optional($0.id),$0.name) })
   HStack(spacing:6) {
    Button("Paste") { importText = NSPasteboard.general.string(forType:.string) ?? ""; importing = true }
    Button("Copy") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(rows.map { $0.link }.joined(separator:"\n"),forType:.string) }.disabled(rows.isEmpty)
    Button(testing ? "Testing…" : "Test") { testing = true; Task { await store.testBatch(rows); testing = false } }.disabled(testing || rows.isEmpty)
    Button("Sync") { Task { for item in groups { await store.refresh(item) } } }.disabled(groups.isEmpty)
    Spacer(); if store.busy { ProgressView().controlSize(.small) }
   }.buttonStyle(Outline()).disabled(store.busy)
   HStack { Text(String(rows.count)+(rows.count == 1 ? " server" : " servers")).foregroundStyle(.secondary); Spacer()
    ChoiceList(title:"Order",selection:$order,items:[(0,"Original order"),(1,"Name"),(2,"Latency")]).frame(width:150)
   }
   if rows.isEmpty { Text(store.saved.profiles.isEmpty ? "Paste a subscription URL or a server configuration." : "No matching servers").foregroundStyle(.secondary).frame(maxHeight:.infinity) }
   else { ScrollView { LazyVStack(spacing:6) { ForEach(rows) { profile in profileRow(profile) } } } }
  }.padding(.horizontal,16).padding(.vertical,10)
 }
 private func profileRow(_ profile: Profile,home:Bool = false) -> some View {
  let connected = store.active == profile.id
  let selected = store.saved.selected == profile.id
  let flag = profile.name.first { c in c.unicodeScalars.count == 2 && c.unicodeScalars.allSatisfy { (127462...127487).contains(Int($0.value)) } }
  return HStack(spacing:10) {
   Button {
    if home { group = profile.subscription; search = ""; tab = 1 }
    else { store.saved.selected = profile.id }
   } label: {
    HStack(spacing:10) {
     ZStack {
      Circle().stroke(selected && !home ? qBlue : Color.secondary.opacity(0.2),lineWidth:3).frame(width:40,height:40)
      if let flag { Text(String(flag)).font(.system(size:30)).frame(width:32,height:32).clipShape(Circle()) }
      else { Image(systemName:connected ? "checkmark" : "globe").font(.title2).foregroundStyle(connected ? qBlue : Color.secondary) }
     }
     VStack(alignment:.leading,spacing:6) {
      Text(profile.name).font(.system(size:15,weight:.medium)).lineLimit(1)
      HStack { Text(profile.supported ? profile.proto+(profile.usesXray ? " · Xray" : "")+(connected ? " / Connected" : "") : "Unsupported").foregroundStyle(profile.supported ? Color.secondary : .orange); Spacer()
       if let ms = profile.latency { Text(ms < 0 ? "Timeout" : String(ms)+" ms").foregroundStyle(ms < 0 || ms > 999 ? Color.red : ms >= 500 ? .yellow : .green) }
      }.font(.system(size:11))
     }
     if home { Image(systemName:"chevron.right").frame(width:34,height:34).background(.primary.opacity(0.06),in:Circle()) }
    }.contentShape(Rectangle())
   }.buttonStyle(.plain)
   if !home { Button(connected ? "Stop" : "Connect") {
    if store.legacy?.id == profile.id && !connected { replacing = profile.id; addingSubscription = true }
    else { Task { await store.toggle(profile.id) } }
   }.buttonStyle(Outline()).disabled(!profile.supported) }
  }.padding(.horizontal,14).frame(height:home ? 66 : 72).background(card,in:RoundedRectangle(cornerRadius:22)).disabled(store.busy)
   .contextMenu {
    if profile.subscription == nil && profile.proto.uppercased() == "HTTP" {
     Button("Replace with subscription…") { replacing = profile.id; addingSubscription = true }
    }
    Button("Rename…") { editName = profile.name; editing = profile }
    Button("Share QR code") { sharing = profile }.disabled(profile.link.isEmpty)
    Button("Copy share link") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(profile.link,forType:.string) }
    Button("Copy outbound JSON") { NSPasteboard.general.clearContents(); NSPasteboard.general.setString(profile.outbound,forType:.string) }
    Button("Test TCP latency") { Task { await store.latency(profile) } }
    Divider()
    Button("Delete",role:.destructive) { Task { await store.remove(profile) } }
   }
 }
 private var activity: some View {
  VStack(alignment:.leading,spacing:16) {
   HStack { heading(2,"Every connection. One clear view."); Button("Clear") { store.events = [] } }
   Label(store.active == nil ? "Core stopped" : (store.xray.running ? "Xray running" : "QarchCore running"),systemImage:store.active == nil ? "circle" : "checkmark.circle.fill").foregroundStyle(store.active == nil ? Color.secondary : qBlue)
   Tabs(names:["Traffic","Connections","Logs"],selection:$liveTab)
   if liveTab == 0 {
    section(store.saved.preferences.usesTunnel ? "VPN traffic · last 60 samples" : "Core traffic · last 60 samples") {
     TrafficGraph(history:store.history)
     HStack { Text("↓ "+store.downloadRate).foregroundStyle(qBlue); Spacer(); Text("↑ "+store.uploadRate).foregroundStyle(.teal) }.monospacedDigit()
    }
   }
   if liveTab == 1 {
    Text("Live QarchCore sockets · "+String(store.sockets.count)).font(.headline)
    if store.sockets.isEmpty { Text("No open connections").foregroundStyle(.secondary) }
    ScrollView { LazyVStack(alignment:.leading) { ForEach(Array(store.sockets.enumerated()),id:\.offset) { _,line in
     Text(line).font(.system(size:11,design:.monospaced)).textSelection(.enabled).padding(12).frame(maxWidth:.infinity,alignment:.leading).background(card,in:RoundedRectangle(cornerRadius:14))
    } } }
   } else {
   Text("Connection events stay on this Mac. No server credentials are written to this log.").font(.caption).foregroundStyle(.secondary)
   ScrollView { VStack(alignment:.leading,spacing:10) { ForEach(Array(store.events.enumerated()),id:\.offset) { _, event in Text(event).font(.system(size:11,design:.monospaced)).textSelection(.enabled).frame(maxWidth:.infinity,alignment:.leading) } } }
   }
  }.padding(.horizontal,16).padding(.vertical,10)
 }
 private var modes: some View {
  let selected = store.saved.preferences.usesTunnel ? 2 : (store.saved.preferences.systemProxy ? 1 : 0)
  return HStack(spacing:5) {
   ForEach(0..<3,id:\.self) { i in
    ModeChoice(index:i,selected:selected == i) {
     var prefs = store.saved.preferences
     prefs.usesTunnel = i == 2
     prefs.systemProxy = i == 1
     store.saved.preferences = prefs
    }
   }
  }.disabled(store.active != nil || store.busy)
 }
 private func chooseApp(blocked:Bool) {
  let panel = NSOpenPanel(); panel.allowedContentTypes = [.applicationBundle]
  panel.directoryURL = URL(fileURLWithPath:"/Applications")
  guard panel.runModal() == .OK, let url = panel.url, let name = Bundle(url:url)?.executableURL?.lastPathComponent else { return }
  let key:WritableKeyPath<Preferences,String?> = blocked ? \.blockedApps : \.directApps
  var lines = (store.saved.preferences[keyPath:key] ?? "").split(whereSeparator:{$0.isNewline}).map(String.init)
  if !lines.contains(name) { lines.append(name); store.saved.preferences[keyPath:key] = lines.joined(separator:"\n") }
 }
 private var network: some View {
  ScrollView {
   VStack(alignment:.leading,spacing:18) {
    heading(3,"Protection, routing and DNS.")
    Tabs(names:["Protection","DNS","Rules","Sharing"],selection:$networkTab)
    if networkTab == 0 {
    section("Connection mode") {
     HStack { Text("Local port"); Spacer(); TextField("Port",value:$store.saved.preferences.port,format:.number.grouping(.never)).inputSurface().frame(width:84) }
     modes
     Toggle("Keep local devices accessible",isOn:$store.saved.preferences.bypassLAN)
    }.disabled(store.active != nil || store.busy)
    } else if networkTab == 1 {
     section("DNS") {
     if store.saved.preferences.usesTunnel {
      Text("DNS over HTTPS").font(.caption).foregroundStyle(.secondary)
      ChoiceList(title:"DNS over HTTPS",selection:Binding(get:{store.saved.preferences.quad9 ?? false},set:{store.saved.preferences.quad9 = $0}),items:[(false,"Cloudflare"),(true,"Quad9")])
     } else { Text("Local and system proxy modes use the macOS resolver. Select TUN VPN for encrypted DNS.").foregroundStyle(.secondary) }
     }.disabled(store.active != nil || store.busy)
    }
    if networkTab == 2 { directRules }
    if networkTab == 3 { sharingPanel }
    if networkTab < 2 {
     Text(store.saved.preferences.usesTunnel ? "Routes IPv4 and IPv6 through the VPN. Approve the macOS administrator prompt. DNS goes through the relay. Disconnect other VPNs first." : (store.saved.preferences.systemProxy ? "macOS proxy settings are restored on disconnect." : "Use the local HTTP/SOCKS port in your app.")).font(.caption).foregroundStyle(.secondary)
    }
    if networkTab == 0 && store.saved.preferences.usesTunnel { appRules }
   }.padding(.horizontal,16).padding(.vertical,10)
  }
 }
 private var appRules:some View {
  Group {
     section("App routing") {
      HStack { Text("Block connections"); Spacer(); Button("Choose App") { chooseApp(blocked:true) } }
      TextEditor(text:Binding(get:{store.saved.preferences.blockedApps ?? ""},set:{store.saved.preferences.blockedApps = $0})).frame(height:48).editorSurface()
      HStack { Text("Bypass VPN"); Spacer(); Button("Choose App") { chooseApp(blocked:false) } }
      TextEditor(text:Binding(get:{store.saved.preferences.directApps ?? ""},set:{store.saved.preferences.directApps = $0})).frame(height:48).editorSurface()
      Text("One executable name per line, including helpers. Block takes priority. Unidentified traffic uses the VPN. Reconnect to apply.").font(.caption).foregroundStyle(.secondary)
     }.disabled(store.active != nil || store.busy)
    }
 }
 @ViewBuilder private var directRules:some View {
    section("Direct routing") {
     Text("Domains").font(.caption).foregroundStyle(.secondary)
     TextEditor(text:$store.saved.preferences.bypassDomains).font(.system(size:12,design:.monospaced)).frame(height:65).editorSurface()
     Text("IP addresses and CIDR ranges").font(.caption).foregroundStyle(.secondary)
     TextEditor(text:$store.saved.preferences.bypassIPs).font(.system(size:12,design:.monospaced)).frame(height:65).editorSurface()
     Text("One entry per line. Changes apply on the next connection.").font(.caption).foregroundStyle(.secondary)
    }.disabled(store.active != nil || store.busy)
 }
 private func option(_ title:String,_ key:WritableKeyPath<Preferences,Bool?>,_ defaultValue:Bool = false) -> some View {
  Toggle(title,isOn:Binding(get:{store.saved.preferences[keyPath:key] ?? defaultValue},set:{store.saved.preferences[keyPath:key] = $0}))
 }
 @ViewBuilder private var sharingDetails:some View {
  if let host = store.shareAddress {
   Text(host+" · port "+String(min(store.saved.preferences.port,65535)+1)).textSelection(.enabled)
   if store.active != nil, let password = store.sharePassword {
    Text("Username · qarch")
    Toggle("Show session password",isOn:$showPassword)
    if showPassword { Text(password).font(.system(.caption,design:.monospaced)).textSelection(.enabled) }
   } else { Text("Connect to generate a session password.") }
  }
 }
 private var sharingPanel:some View {
  section("Share over the local network") {
   Text("On a trusted Wi-Fi network, choose this Mac’s private address before connecting. Configure HTTP or SOCKS5 on the other device. Credentials travel over the LAN without encryption.").foregroundStyle(.secondary)
   Text("Listen on").font(.caption).foregroundStyle(.secondary)
   ChoiceList<String?>(title:"Listen on",selection:$store.shareAddress,items:[(nil,"Off")] + LAN.addresses.map { (Optional($0),$0) }).disabled(store.busy || store.active != nil)
   sharingDetails
  }
 }
 private var startupPanel:some View {
  section("Startup & background") {
   Toggle("Open at login",isOn:Binding(get:{atLogin},set:{ enable in
    do {
     if enable { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }
     atLogin = SMAppService.mainApp.status == .enabled
     if enable && !atLogin { SMAppService.openSystemSettingsLoginItems() }
    } catch { store.error = "Could not change login items. Check System Settings → General → Login Items." }
   }))
   option("Remember my last server",\.remember,true)
   option("Keep running when closed",\.background)
   option("Reconnect after sleep",\.reconnect)
   Divider()
   option("Refresh subscriptions hourly",\.refreshHourly)
   option("Choose the fastest server",\.fastest)
   option("Use VPN for subscription updates",\.viaVPN)
  }
 }
 private var settings: some View {
  ScrollView {
   VStack(alignment:.leading,spacing:18) {
    heading(4,"Make Qarch work your way.")
    Tabs(names:["General","Apps","Updates","Advanced"],selection:$settingsTab)
    if settingsTab == 0 {
     startupPanel
     section("Appearance") {
      Tabs(names:["Dark","Light"],selection:Binding(get:{store.saved.preferences.dark ? 0 : 1},set:{store.saved.preferences.dark = $0 == 0}))
     }
     Text("Changes are saved automatically.").foregroundStyle(.secondary)
     Button("Open data folder") { NSWorkspace.shared.open(Disk.directory) }.buttonStyle(Outline())
    } else if settingsTab == 2 {
    section("Updates") {
     Toggle("Check for updates automatically",isOn:$store.saved.preferences.autoUpdates)
     Button("Check GitHub for updates") { Task { await store.checkUpdates() } }
     Text("Qarch "+Store.version+" · macOS 13+").font(.caption).foregroundStyle(.secondary)
    }
    } else if settingsTab == 1 {
     appRules
     Text("App rules apply in TUN mode.").font(.caption).foregroundStyle(.secondary)
    } else {
    section("Subscriptions") {
     ForEach(store.saved.subscriptions) { subscription in
      HStack { VStack(alignment:.leading) { Text(subscription.name).lineLimit(1); if let date = subscription.updated { Text(date,style:.date).font(.caption).foregroundStyle(.secondary) } }; Spacer(); Button("Refresh") { Task { await store.refresh(subscription) } }; Button(role:.destructive) { removal = subscription } label: { Image(systemName:"trash") } }.disabled(store.busy)
     }
     Button("Add subscription") { replacing = store.legacy?.id; addingSubscription = true }
    }
    section("Data & recovery") {
     Button("Export backup…") { exportBackup() }
     Button("Import backup…") { importBackup() }.disabled(store.active != nil || store.busy)
     Button("Restore system proxy") { Task { await store.recover() } }
     Text("Backups contain server credentials. Store them privately.").font(.caption).foregroundStyle(.secondary)
    }
    }
    Text("Native macOS · Xray 26.12.22 · sing-box 1.14.12\nNetwork → Sharing provides an authenticated LAN proxy.").font(.caption).foregroundStyle(.secondary)
   }.padding(.horizontal,16).padding(.vertical,10)
  }
 }
 private func section<Content:View>(_ title: String,@ViewBuilder content: () -> Content) -> some View {
  VStack(alignment:.leading,spacing:12) { Text(title).font(.system(size:13,weight:.semibold)); content() }.buttonStyle(Outline()).frame(maxWidth:.infinity,alignment:.leading).padding(16).background(card,in:RoundedRectangle(cornerRadius:22))
 }
 private func submit(_ explicit:Bool) {
  let raw = explicit ? subscriptionURL : importText
  sheetError = nil
  Task {
   do {
    group = try await store.ingest(raw,name:explicit ? subscriptionName : "",explicit:explicit,replacing:explicit ? replacing : nil)
    importText = ""; subscriptionName = ""; subscriptionURL = ""; replacing = nil
    importing = false; addingSubscription = false; search = ""; tab = 1
   } catch { sheetError = error.localizedDescription }
  }
 }
 private var importSheet: some View { entry(false) }
 private var subscriptionSheet: some View { entry(true) }
 private func entry(_ explicit:Bool) -> some View {
  VStack(alignment:.leading,spacing:16) {
   Text(explicit ? (replacing == nil ? "Add subscription" : "Replace with subscription") : "Import profiles").font(.title2.bold())
   if explicit {
    TextField("Group name (optional)",text:$subscriptionName).inputSurface()
    SecureField("Original HTTPS subscription URL",text:$subscriptionURL).inputSurface()
    if replacing != nil { Text("Paste the original link, including the path and parameters. The old proxy is removed only after a successful import.").foregroundStyle(.secondary) }
   } else {
    Text("Paste an HTTPS subscription URL, server links, Base64, Clash YAML, WireGuard or JSON.").foregroundStyle(.secondary)
    TextEditor(text:$importText).font(.system(size:12,design:.monospaced)).frame(height:180).editorSurface()
   }
   if let sheetError { Text(sheetError).foregroundStyle(.red).fixedSize(horizontal:false,vertical:true) }
   HStack {
    Button("Paste") { let value = NSPasteboard.general.string(forType:.string) ?? ""; if explicit { subscriptionURL = value } else { importText = value } }
    Spacer()
    if store.busy { ProgressView().controlSize(.small) }
    Button("Cancel") { importing = false; addingSubscription = false }.keyboardShortcut(.cancelAction)
    Button(explicit || Feed.matches(Feed.unwrap(importText)) ? "Sync" : "Import") { submit(explicit) }.keyboardShortcut(.defaultAction).disabled(Feed.clean(explicit ? subscriptionURL : importText).isEmpty)
   }
  }.disabled(store.busy).interactiveDismissDisabled(store.busy).onDisappear { sheetError = nil; replacing = nil; subscriptionURL = ""; subscriptionName = ""; importText = "" }.padding(24).frame(width:380).buttonStyle(Outline()).background(store.saved.preferences.dark ? qNavy : Color.white)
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
    store.saved = try SavedState.load(data); group = nil
   } catch { store.error = "Backup could not be read" }
  }
 }
}
struct WindowDragArea: NSViewRepresentable {
 class DragView: NSView { override var mouseDownCanMoveWindow: Bool { true } }
 func makeNSView(context:Context) -> NSView { DragView() }
 func updateNSView(_ nsView:NSView,context:Context) {}
}

struct Outline:ButtonStyle {
 func makeBody(configuration:ButtonStyleConfiguration) -> some View {
  configuration.label.font(.system(size:12,weight:.medium)).padding(.horizontal,11).frame(height:34).background(Color.primary.opacity(configuration.isPressed ? 0.12 : 0.001),in:RoundedRectangle(cornerRadius:14)).overlay(RoundedRectangle(cornerRadius:14).stroke(Color.secondary.opacity(0.55)))
 }
}

struct Tabs:View {
 let names:[String]
 @Binding var selection:Int
 var body:some View {
  HStack(spacing:4) {
   ForEach(names.indices,id:\.self) { i in
    Button { selection = i } label: {
     Text(names[i]).font(.system(size:12,weight:.medium)).frame(maxWidth:.infinity).frame(height:38).background(selection == i ? qBlue.opacity(0.20) : Color.clear,in:RoundedRectangle(cornerRadius:14)).contentShape(Rectangle())
    }.buttonStyle(.plain)
   }
  }
 }
}
