import CoreGraphics
import Foundation
import ImageIO

/// An 8-bit RGBA image in memory, origin top-left, row-major.
struct RGBAImage {
    let width: Int
    let height: Int
    var data: [UInt8]

    init(width: Int, height: Int, data: [UInt8]) {
        self.width = width
        self.height = height
        self.data = data
    }

    init(width: Int, height: Int, fill: (UInt8, UInt8, UInt8, UInt8) = (0, 0, 0, 0)) {
        self.width = width
        self.height = height
        var d = [UInt8](repeating: 0, count: width * height * 4)
        for i in stride(from: 0, to: d.count, by: 4) {
            d[i] = fill.0; d[i + 1] = fill.1; d[i + 2] = fill.2; d[i + 3] = fill.3
        }
        data = d
    }

    /// Draws `cg` into a premultiplied RGBA buffer (alpha is irrelevant for screenshots).
    init(cgImage cg: CGImage) {
        width = cg.width
        height = cg.height
        var d = [UInt8](repeating: 0, count: width * height * 4)
        let cs = CGColorSpace(name: CGColorSpace.sRGB)!
        d.withUnsafeMutableBytes { buf in
            let ctx = CGContext(data: buf.baseAddress, width: cg.width, height: cg.height,
                                bitsPerComponent: 8, bytesPerRow: cg.width * 4, space: cs,
                                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
            ctx.draw(cg, in: CGRect(x: 0, y: 0, width: cg.width, height: cg.height))
        }
        data = d
    }

    static func load(path: String) -> RGBAImage? {
        guard let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: path) as CFURL, nil),
              let cg = CGImageSourceCreateImageAtIndex(src, 0, nil) else { return nil }
        return RGBAImage(cgImage: cg)
    }

    @inline(__always) func px(_ x: Int, _ y: Int) -> (r: Int, g: Int, b: Int, a: Int) {
        let i = (y * width + x) * 4
        return (Int(data[i]), Int(data[i + 1]), Int(data[i + 2]), Int(data[i + 3]))
    }

    @inline(__always) func inside(_ x: Int, _ y: Int) -> Bool {
        x >= 0 && y >= 0 && x < width && y < height
    }

    /// Bilinear sample at a fractional position (clamped to the edges).
    func sample(_ x: Double, _ y: Double) -> (Double, Double, Double, Double) {
        let xc = min(max(x, 0), Double(width - 1)), yc = min(max(y, 0), Double(height - 1))
        let x0 = Int(xc), y0 = Int(yc)
        let x1 = min(x0 + 1, width - 1), y1 = min(y0 + 1, height - 1)
        let fx = xc - Double(x0), fy = yc - Double(y0)
        var out = [0.0, 0.0, 0.0, 0.0]
        for c in 0..<4 {
            let a = Double(data[(y0 * width + x0) * 4 + c]), b = Double(data[(y0 * width + x1) * 4 + c])
            let cc = Double(data[(y1 * width + x0) * 4 + c]), d = Double(data[(y1 * width + x1) * 4 + c])
            out[c] = (a * (1 - fx) + b * fx) * (1 - fy) + (cc * (1 - fx) + d * fx) * fy
        }
        return (out[0], out[1], out[2], out[3])
    }

    func crop(x: Int, y: Int, w: Int, h: Int) -> RGBAImage {
        var out = RGBAImage(width: w, height: h)
        for yy in 0..<h {
            for xx in 0..<w where inside(x + xx, y + yy) {
                let s = ((y + yy) * width + x + xx) * 4, d = (yy * w + xx) * 4
                out.data[d] = data[s]; out.data[d + 1] = data[s + 1]
                out.data[d + 2] = data[s + 2]; out.data[d + 3] = data[s + 3]
            }
        }
        return out
    }

    func cgImage() -> CGImage {
        let cs = CGColorSpace(name: CGColorSpace.sRGB)!
        let provider = CGDataProvider(data: Data(data) as CFData)!
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32,
                       bytesPerRow: width * 4, space: cs,
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)!
    }

    func writePNG(_ path: String) {
        guard let dest = CGImageDestinationCreateWithURL(URL(fileURLWithPath: path) as CFURL,
                                                         "public.png" as CFString, 1, nil) else { return }
        CGImageDestinationAddImage(dest, cgImage(), nil)
        CGImageDestinationFinalize(dest)
    }
}

/// Simple colour classes used throughout the parser.
enum Pixel {
    /// Card face white (allows for slight compression noise).
    @inline(__always) static func isWhite(_ p: (r: Int, g: Int, b: Int, a: Int)) -> Bool {
        p.r >= 215 && p.g >= 215 && p.b >= 215 && max(p.r, p.g, p.b) - min(p.r, p.g, p.b) < 30
    }
}
