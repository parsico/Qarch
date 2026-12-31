import SwiftUI

private struct InputSurface: ViewModifier {
 @FocusState private var focused: Bool
 @State private var hover = false
 @Environment(\.isEnabled) var enabled
 func body(content: Content) -> some View {
  let shape = RoundedRectangle(cornerRadius:12,style:.continuous)
  content.focused($focused).padding(.horizontal,11).padding(.vertical,9)
   .background(Color.primary.opacity(hover && enabled ? 0.09 : 0.045),in:shape)
   .overlay(shape.strokeBorder(focused ? qBlue : Color.secondary.opacity(0.32),lineWidth:focused ? 1.5 : 1).allowsHitTesting(false))
   .onHover { hover = $0 }
 }
}
extension View {
 func inputSurface() -> some View { textFieldStyle(.plain).modifier(InputSurface()) }
 func editorSurface() -> some View { scrollContentBackground(.hidden).modifier(InputSurface()) }
}

struct ChoiceList<Value:Hashable>: View {
 let title:String
 @Binding var selection:Value
 let items:[(Value,String)]
 @State private var expanded = false
 @Environment(\.isEnabled) var enabled
 var body:some View {
  let name = items.first { $0.0 == selection }?.1 ?? title
  VStack(spacing:3) {
   Button { expanded.toggle() } label: {
    HStack(spacing:6) {
     Text(name).lineLimit(1); Spacer(minLength:0)
     Image(systemName:expanded ? "chevron.up" : "chevron.down").font(.system(size:10,weight:.bold)).foregroundStyle(qBlue)
    }.padding(.horizontal,12).frame(height:34).contentShape(Rectangle())
   }.buttonStyle(.plain).accessibilityLabel(title).accessibilityValue(name).accessibilityHint(expanded ? "Collapse" : "Expand")
   if expanded && enabled {
    Divider()
    ScrollView {
     LazyVStack(spacing:0) {
      ForEach(items.indices,id:\.self) { i in
       let item = items[i]
       Button { selection = item.0; expanded = false } label: {
        HStack { Text(item.1).lineLimit(1); Spacer(minLength:0)
         if selection == item.0 { Image(systemName:"checkmark").foregroundStyle(qBlue) }
        }.padding(.horizontal,9).frame(height:30).background(selection == item.0 ? qBlue.opacity(0.13) : .clear,in:RoundedRectangle(cornerRadius:9)).contentShape(Rectangle())
       }.buttonStyle(.plain)
      }
     }
    }.frame(height:CGFloat(min(items.count,5)*30)).padding([.horizontal,.bottom],4)
     .onExitCommand { expanded = false }
   }
  }.font(.system(size:12,weight:.medium)).background(Color.primary.opacity(0.05),in:RoundedRectangle(cornerRadius:12))
   .overlay(RoundedRectangle(cornerRadius:12).strokeBorder(expanded ? qBlue : Color.secondary.opacity(0.32)).allowsHitTesting(false))
   .onChange(of:enabled) { if !$0 { expanded = false } }
 }
}

struct WindowAction:ButtonStyle {
 var close = false
 @State private var hover = false
 func makeBody(configuration:ButtonStyleConfiguration) -> some View {
  configuration.label.font(.system(size:11,weight:.semibold)).foregroundStyle(hover && close ? Color.white : Color.primary)
   .background(hover ? (close ? Color.red : qBlue.opacity(0.22)) : Color.primary.opacity(0.055),in:RoundedRectangle(cornerRadius:7))
   .opacity(configuration.isPressed ? 0.65 : 1).contentShape(Rectangle()).onHover { hover = $0 }
 }
}

struct ModeChoice:View {
 let index:Int
 let selected:Bool
 let action:()->Void
 @State private var hover = false
 @Environment(\.isEnabled) var enabled
 var body:some View {
  let shape = Capsule()
  Button(action:action) {
   HStack(spacing:5) {
    Image(systemName:["desktopcomputer","globe","shield.lefthalf.filled"][index]).foregroundStyle(selected ? qBlue : Color.secondary)
    Text(["Local","System Proxy","TUN VPN"][index]).lineLimit(1).minimumScaleFactor(0.88)
   }.font(.system(size:12,weight:.semibold)).frame(maxWidth:.infinity).frame(height:36)
    .background(selected ? qBlue.opacity(0.17) : Color.primary.opacity(hover && enabled ? 0.1 : 0.035),in:shape)
    .overlay(shape.strokeBorder(selected ? qBlue : Color.secondary.opacity(0.36))).contentShape(shape)
  }.buttonStyle(.plain).onHover { hover = $0 }.accessibilityAddTraits(selected ? .isSelected : [])
   .help(enabled ? "Select connection mode" : "Disconnect to change mode")
 }
}
