import CoreGraphics
import CoreText
import Foundation

/// Reads small numbers drawn in the game's pixel font (the Hands / Discards counters) by matching
/// each glyph against digits rendered from m6x11plus.ttf. Vision OCR misreads this font's "4"
/// (as "Ч", or not at all), so it is only used to find the labels.
final class DigitReader: @unchecked Sendable {   // immutable after init
    private let gw = 6, gh = 11                   // every digit of m6x11plus is 6x11 font pixels
    private var templates: [(digit: Int, grid: [Float], aspect: Double)] = []

    init?(fontPath: String) {
        guard let descs = CTFontManagerCreateFontDescriptorsFromURL(URL(fileURLWithPath: fontPath) as CFURL)
                as? [CTFontDescriptor], let d = descs.first else { return nil }
        let font = CTFontCreateWithFontDescriptor(d, 160, nil)
        for digit in 0...9 {
            let w = 240, h = 240
            guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w,
                                      space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)
            else { return nil }
            ctx.setFillColor(gray: 0, alpha: 1)
            ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
            ctx.setShouldAntialias(false)
            let attr = NSAttributedString(string: String(digit), attributes: [
                NSAttributedString.Key(kCTFontAttributeName as String): font,
                NSAttributedString.Key(kCTForegroundColorFromContextAttributeName as String): true])
            ctx.setFillColor(gray: 1, alpha: 1)
            ctx.textPosition = CGPoint(x: 40, y: 40)
            CTLineDraw(CTLineCreateWithAttributedString(attr), ctx)
            guard let data = ctx.data else { return nil }
            let p = data.bindMemory(to: UInt8.self, capacity: w * h)
            var mask = [Bool](repeating: false, count: w * h)
            for i in 0..<(w * h) { mask[i] = p[i] > 127 }
            guard let box = Self.bbox(mask, w, h) else { return nil }
            templates.append((digit, grid(mask, w, box), Double(box.width) / Double(box.height)))
        }
    }

    private static func bbox(_ m: [Bool], _ w: Int, _ h: Int) -> (x: Int, y: Int, width: Int, height: Int)? {
        var x0 = w, y0 = h, x1 = -1, y1 = -1
        for y in 0..<h { for x in 0..<w where m[y * w + x] { x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y) } }
        return x1 < 0 ? nil : (x0, y0, x1 - x0 + 1, y1 - y0 + 1)
    }

    /// Coverage of each font pixel of the glyph's bounding box (gw x gh of them), measured over the
    /// middle half of the pixel so scaling blur at its edges doesn't count.
    private func grid(_ m: [Bool], _ w: Int, _ b: (x: Int, y: Int, width: Int, height: Int)) -> [Float] {
        var g = [Float](repeating: 0, count: gw * gh)
        let pw = Double(b.width) / Double(gw), ph = Double(b.height) / Double(gh)
        for gy in 0..<gh {
            for gx in 0..<gw {
                let xa = b.x + Int(pw * (Double(gx) + 0.25)), xb = max(xa + 1, b.x + Int((pw * (Double(gx) + 0.75)).rounded(.up)))
                let ya = b.y + Int(ph * (Double(gy) + 0.25)), yb = max(ya + 1, b.y + Int((ph * (Double(gy) + 0.75)).rounded(.up)))
                var n = 0, on = 0
                for y in ya..<yb { for x in xa..<xb { n += 1; if m[y * w + x] { on += 1 } } }
                g[gy * gw + gx] = Float(on) / Float(max(n, 1))
            }
        }
        return g
    }

    /// Reads the number whose glyphs are the bright pixels in `r` (image pixels), or nil.
    /// `glyph` says which pixels are digit fill; the default takes bright or strongly coloured ones
    /// (the red Discards and blue Hands numbers), leaving out dark shadows and panels.
    func read(_ img: RGBAImage, in r: CGRect,
              glyph: ((r: Int, g: Int, b: Int, a: Int)) -> Bool = { max($0.r, $0.g, $0.b) >= 170 && ($0.r + $0.g + $0.b) / 3 >= 70 })
        -> Int? {
        let x0 = max(0, Int(r.minX)), y0 = max(0, Int(r.minY))
        let x1 = min(img.width, Int(r.maxX)), y1 = min(img.height, Int(r.maxY))
        let w = x1 - x0, h = y1 - y0
        guard w > 4, h > 4 else { return nil }
        var mask = [Bool](repeating: false, count: w * h)
        for y in 0..<h {
            for x in 0..<w {
                mask[y * w + x] = glyph(img.px(x0 + x, y0 + y))
            }
        }
        // Connected components (8-neighbour).
        var label = [Int](repeating: -1, count: w * h)
        var comps: [(x: Int, y: Int, width: Int, height: Int, n: Int)] = []
        for start in 0..<(w * h) where mask[start] && label[start] < 0 {
            var stack = [start], minX = w, minY = h, maxX = 0, maxY = 0, n = 0
            label[start] = comps.count
            while let i = stack.popLast() {
                let x = i % w, y = i / w
                n += 1; minX = min(minX, x); maxX = max(maxX, x); minY = min(minY, y); maxY = max(maxY, y)
                for dy in -1...1 {
                    for dx in -1...1 {
                        let nx = x + dx, ny = y + dy
                        guard nx >= 0, ny >= 0, nx < w, ny < h else { continue }
                        let j = ny * w + nx
                        if mask[j] && label[j] < 0 { label[j] = comps.count; stack.append(j) }
                    }
                }
            }
            comps.append((minX, minY, maxX - minX + 1, maxY - minY + 1, n))
        }
        // Digits: the tallest components and those about as tall, sharing a baseline.
        // Not glyphs: thin lines (panel borders) and anything cut by the box edge.
        comps = comps.filter {
            $0.x > 0 && $0.y > 0 && $0.x + $0.width < w && $0.y + $0.height < h
                && Double($0.width) > 0.15 * Double($0.height) && Double($0.width) < 1.3 * Double($0.height)
        }
        guard let tallest = comps.max(by: { $0.height < $1.height }), tallest.height >= 6 else { return nil }
        let glyphs = comps.filter {
            Double($0.height) > 0.75 * Double(tallest.height)
                && abs(($0.y + $0.height) - (tallest.y + tallest.height)) <= max(2, tallest.height / 6)
        }.sorted { $0.x < $1.x }
        if ProcessInfo.processInfo.environment["DIGITS_DEBUG"] != nil {
            print("digits in \(r): \(comps.count) comps, glyphs \(glyphs.map { "\($0)" })")
        }
        guard !glyphs.isEmpty, glyphs.count <= 3 else { return nil }
        var value = 0
        for gph in glyphs {
            var m = [Bool](repeating: false, count: gph.width * gph.height)
            for y in 0..<gph.height {
                for x in 0..<gph.width where mask[(gph.y + y) * w + gph.x + x] { m[y * gph.width + x] = true }
            }
            let g = grid(m, gph.width, (0, 0, gph.width, gph.height))
            let aspect = Double(gph.width) / Double(gph.height)
            var best: (Int, Double) = (-1, .infinity), second = Double.infinity
            for t in templates {
                var s = 0.0
                for i in 0..<g.count { let d = Double(g[i] - t.grid[i]); s += d * d }
                s = s / Double(g.count) + 0.5 * pow(log(aspect / t.aspect), 2)
                if s < best.1 { second = best.1; best = (t.digit, s) } else if s < second { second = s }
            }
            if ProcessInfo.processInfo.environment["DIGITS_DEBUG"] != nil {
                print("digit comp \(gph) -> \(best.0) \(best.1) (next \(second))")
            }
            // Exact font pixels score ~0; a wrong digit differs in several of the 66 pixels (>= ~0.05).
            guard best.1 < 0.1, best.1 < 0.5 * second else { return nil }
            value = value * 10 + best.0
        }
        return value
    }
}
