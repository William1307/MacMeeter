// SPDX-License-Identifier: GPL-3.0-or-later
// Draws the DMG window background at 1x and 2x: swift packaging/dmg_background.swift <out-dir>
// Writes background.png and background@2x.png. Layout constants must match scripts/package_macos.sh.
import AppKit

let size = CGSize(width: 640, height: 420)     // taller than the ~400 pt window content so no title-bar height leaves a gap
let iconY: CGFloat = 180                 // Finder icon centre, same as the AppleScript positions
let appX: CGFloat = 170, appsX: CGFloat = 470
let labelY: CGFloat = 263                // centre of the Finder label under each icon

// Colours from Sources/MacMeeter/Views/Controls.swift (Theme).
func rgb(_ hex: UInt32, _ a: CGFloat = 1) -> NSColor {
    NSColor(srgbRed: CGFloat(hex >> 16 & 0xFF) / 255, green: CGFloat(hex >> 8 & 0xFF) / 255, blue: CGFloat(hex & 0xFF) / 255, alpha: a)
}
let window = rgb(0x121417), text = rgb(0xE8EAED), secondary = rgb(0xB0B6BF), muted = rgb(0x8F96A0)
// Finder cannot set label colour. It drew black labels over this picture in dark mode (macOS 27); in case another
// version draws white, this grey (luminance ~0.18) gives both black and white text ~4.6:1.
let plate = rgb(0x72767D)

func draw(_ s: String, font: NSFont, color: NSColor, centerX: CGFloat, centerY: CGFloat) {
    let str = NSAttributedString(string: s, attributes: [.font: font, .foregroundColor: color])
    let b = str.size()
    str.draw(at: CGPoint(x: (centerX - b.width / 2).rounded(), y: centerY - b.height / 2))
}

func render(scale: CGFloat, to url: URL) {
    let cg = CGContext(data: nil, width: Int(size.width * scale), height: Int(size.height * scale), bitsPerComponent: 8,
                       bytesPerRow: 0, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                       bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
    cg.scaleBy(x: scale, y: -scale)
    cg.translateBy(x: 0, y: -size.height)            // top-left origin, like Finder positions
    NSGraphicsContext.current = NSGraphicsContext(cgContext: cg, flipped: true)

    window.setFill()
    CGRect(origin: .zero, size: size).fill()

    draw("Drag MacMeeter to Applications", font: .systemFont(ofSize: 18, weight: .medium), color: text, centerX: size.width / 2, centerY: 56)

    // Label plates behind Finder's own icon labels.
    plate.setFill()
    for x in [appX, appsX] {
        NSBezierPath(roundedRect: CGRect(x: x - 56, y: labelY - 11, width: 112, height: 22), xRadius: 5, yRadius: 5).fill()
    }

    // Thin arrow from the app to Applications.
    let x0 = appX + 80, x1 = appsX - 86   // the folder artwork fills more of its 128 pt box than the app icon
    muted.setStroke()
    let arrow = NSBezierPath()
    arrow.lineWidth = 1.5
    arrow.lineCapStyle = .round
    arrow.lineJoinStyle = .round
    arrow.move(to: CGPoint(x: x0, y: iconY)); arrow.line(to: CGPoint(x: x1, y: iconY))
    arrow.move(to: CGPoint(x: x1 - 7, y: iconY - 7)); arrow.line(to: CGPoint(x: x1, y: iconY)); arrow.line(to: CGPoint(x: x1 - 7, y: iconY + 7))
    arrow.stroke()

    // Hairline and the first-launch note.
    rgb(0xFFFFFF, 0.08).setFill()
    CGRect(x: 40, y: 324, width: size.width - 80, height: 1).fill()
    draw("When you open it, MacMeeter offers to install its two virtual audio devices.",
         font: .systemFont(ofSize: 12), color: secondary, centerX: size.width / 2, centerY: 352)

    NSGraphicsContext.current = nil
    let dest = CGImageDestinationCreateWithURL(url as CFURL, "public.png" as CFString, 1, nil)!
    CGImageDestinationAddImage(dest, cg.makeImage()!, [kCGImagePropertyDPIWidth: 72 * scale, kCGImagePropertyDPIHeight: 72 * scale] as CFDictionary)
    guard CGImageDestinationFinalize(dest) else { fatalError("could not write \(url.path)") }
}

guard CommandLine.arguments.count == 2 else { fatalError("usage: dmg_background.swift <out-dir>") }
let out = URL(fileURLWithPath: CommandLine.arguments[1])
render(scale: 1, to: out.appendingPathComponent("background.png"))
render(scale: 2, to: out.appendingPathComponent("background@2x.png"))
