// The Mac icon from the iPhone's: macOS doesn't shape icons, so put it in the standard rounded square
// (824 of 1024 points, with a soft shadow below) on a transparent canvas:
//   swift macos/make_mac_icon.swift macos/ios/icon1024.png macos/icon-mac1024.png
import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

let args = CommandLine.arguments
guard args.count == 3,
      let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: args[1]) as CFURL, nil),
      let art = CGImageSourceCreateImageAtIndex(source, 0, nil) else {
    fatalError("usage: make_mac_icon.swift icon1024.png out.png")
}

let size = 1024
let s = CGFloat(size)
let space = CGColorSpace(name: CGColorSpace.sRGB)!
let ctx = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0,
                    space: space, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!

let side = s * 824 / 1024
let tile = CGRect(x: (s - side) / 2, y: (s - side) / 2 + s * 0.01, width: side, height: side)
let shape = CGPath(roundedRect: tile, cornerWidth: side * 0.225, cornerHeight: side * 0.225, transform: nil)

ctx.saveGState()
ctx.setShadow(offset: CGSize(width: 0, height: -s * 0.012), blur: s * 0.03,
              color: CGColor(colorSpace: space, components: [0, 0, 0, 0.45])!)
ctx.addPath(shape)
ctx.setFillColor(CGColor(colorSpace: space, components: [0, 0, 0, 1])!)
ctx.fillPath()
ctx.restoreGState()

ctx.addPath(shape)
ctx.clip()
ctx.draw(art, in: tile)

let image = ctx.makeImage()!
let dest = CGImageDestinationCreateWithURL(URL(fileURLWithPath: args[2]) as CFURL,
                                           UTType.png.identifier as CFString, 1, nil)!
CGImageDestinationAddImage(dest, image, nil)
guard CGImageDestinationFinalize(dest) else { fatalError("could not write \(args[2])") }
