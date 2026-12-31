import SwiftUI
import CoreImage

struct TrafficGraph: View {
 let history:[(Double,Double)]
 var body:some View {
  Canvas { context, size in
   let peak = max(1,history.map { max($0.0,$0.1) }.max() ?? 0)
   for row in 0...4 {
    let y = size.height*CGFloat(row)/4
    var grid = Path(); grid.move(to:CGPoint(x:0,y:y)); grid.addLine(to:CGPoint(x:size.width,y:y))
    context.stroke(grid,with:.color(.secondary.opacity(0.2)))
   }
   for download in [true,false] {
    var path = Path()
    for (index,pair) in history.enumerated() {
     let point = CGPoint(x:size.width*Double(60-history.count+index)/59,y:size.height*(1-(download ? pair.0 : pair.1)/peak))
     if index == 0 { path.move(to:point) } else { path.addLine(to:point) }
    }
    context.stroke(path,with:.color(download ? qBlue : .teal),lineWidth:2)
   }
  }.frame(height:94).overlay { if history.isEmpty { Text("No VPN traffic yet").font(.caption).foregroundStyle(.secondary) } }
 }
}

struct ShareQR: View {
 let profile:Profile
 @Environment(\.dismiss) private var dismiss
 var body:some View {
  VStack(spacing:16) {
   Text(profile.name).font(.headline).lineLimit(1)
   if let qr = CIFilter(name:"CIQRCodeGenerator",parameters:["inputMessage":Data(profile.link.utf8),"inputCorrectionLevel":"M"])?.outputImage,
      let image = CIContext().createCGImage(qr,from:qr.extent) {
    Image(decorative:image,scale:1).interpolation(.none).resizable().frame(width:248,height:248).padding(24).background(.white)
    Text("This code contains server credentials. Share privately.").font(.caption)
   } else { Text("This profile is too large for a QR code.") }
   Button("Done") { dismiss() }.keyboardShortcut(.defaultAction)
  }.padding(20).frame(width:350)
 }
}
