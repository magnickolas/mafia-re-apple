// Draws the app icon, an original fedora on dark red (no game art):
//   swift macos/ios/make_icon.swift macos/ios/icon1024.png
import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

let size = 1024
let s = CGFloat(size)
let space = CGColorSpace(name: CGColorSpace.sRGB)!
let ctx = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0,
                    space: space, bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!

func color(_ r: CGFloat, _ g: CGFloat, _ b: CGFloat, _ a: CGFloat = 1) -> CGColor {
    CGColor(colorSpace: space, components: [r / 255, g / 255, b / 255, a])!
}

// Background: a deep red glow fading to near black.
let glow = CGGradient(colorsSpace: space, colors: [color(122, 18, 28), color(48, 6, 10), color(14, 2, 4)] as CFArray,
                      locations: [0, 0.55, 1])!
ctx.drawRadialGradient(glow, startCenter: CGPoint(x: s * 0.5, y: s * 0.56), startRadius: 0,
                       endCenter: CGPoint(x: s * 0.5, y: s * 0.5), endRadius: s * 0.75, options: [.drawsAfterEndLocation])

// CoreGraphics' y axis points up: the hat sits a little above the middle.
func p(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: s * x, y: s * (1 - y)) }

// The hat's shadow on the brim's underside.
ctx.saveGState()
ctx.setShadow(offset: CGSize(width: 0, height: -s * 0.02), blur: s * 0.05, color: color(0, 0, 0, 0.7))

// Brim: wide, curling up at both ends.
let brim = CGMutablePath()
brim.move(to: p(0.12, 0.595))
brim.addCurve(to: p(0.88, 0.595), control1: p(0.30, 0.755), control2: p(0.70, 0.755))
brim.addCurve(to: p(0.12, 0.595), control1: p(0.70, 0.625), control2: p(0.30, 0.625))
brim.closeSubpath()

// Crown: tapered, with the centre dent on top.
let crown = CGMutablePath()
crown.move(to: p(0.27, 0.64))
crown.addCurve(to: p(0.31, 0.34), control1: p(0.26, 0.52), control2: p(0.27, 0.40))
crown.addCurve(to: p(0.50, 0.33), control1: p(0.37, 0.29), control2: p(0.44, 0.30))
crown.addCurve(to: p(0.69, 0.34), control1: p(0.56, 0.30), control2: p(0.63, 0.29))
crown.addCurve(to: p(0.73, 0.64), control1: p(0.73, 0.40), control2: p(0.74, 0.52))
crown.closeSubpath()

let felt = color(232, 222, 200)
ctx.setFillColor(felt)
ctx.addPath(brim)
ctx.fillPath()
ctx.restoreGState()
// The crown sits on the brim, in front of its far edge.
ctx.saveGState()
ctx.setShadow(offset: CGSize(width: 0, height: -s * 0.012), blur: s * 0.03, color: color(0, 0, 0, 0.45))
ctx.setFillColor(felt)
ctx.addPath(crown)
ctx.fillPath()
ctx.restoreGState()

// Shading on the crown's sides, and the dent's crease.
ctx.saveGState()
ctx.addPath(crown)
ctx.clip()
let side = CGGradient(colorsSpace: space, colors: [color(0, 0, 0, 0.28), color(0, 0, 0, 0), color(0, 0, 0, 0.32)] as CFArray,
                      locations: [0, 0.5, 1])!
ctx.drawLinearGradient(side, start: p(0.26, 0.5), end: p(0.74, 0.5), options: [])
ctx.setStrokeColor(color(150, 138, 118))
ctx.setLineWidth(s * 0.012)
ctx.setLineCap(.round)
ctx.move(to: p(0.50, 0.34))
ctx.addCurve(to: p(0.50, 0.47), control1: p(0.48, 0.38), control2: p(0.49, 0.43))
ctx.strokePath()
ctx.restoreGState()

// Band: dark red, just above the brim.
let band = CGMutablePath()
band.move(to: p(0.268, 0.535))
band.addCurve(to: p(0.732, 0.535), control1: p(0.40, 0.555), control2: p(0.60, 0.555))
band.addLine(to: p(0.738, 0.632))
band.addCurve(to: p(0.262, 0.632), control1: p(0.60, 0.655), control2: p(0.40, 0.655))
band.closeSubpath()
ctx.setFillColor(color(96, 10, 18))
ctx.addPath(band)
ctx.fillPath()

let image = ctx.makeImage()!
let url = URL(fileURLWithPath: CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "icon1024.png")
let dest = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil)!
CGImageDestinationAddImage(dest, image, nil)
guard CGImageDestinationFinalize(dest) else { fatalError("could not write \(url.path)") }
