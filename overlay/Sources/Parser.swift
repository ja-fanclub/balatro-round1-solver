import CoreGraphics
import Foundation

/// Reads the game state from a Balatro screenshot.
///
/// - Text anchors ("0/2", "8/8", "44/52", "Discards", "Hands") come from Vision OCR.
/// - Hand cards: each card's grey left border is found as a long, slightly tilted line; the card's
///   top-left corner is then straightened and matched against the game's own card sprites.
/// - The View Deck table (if the mouse is over the deck) is read cell by cell from pixel brightness.
/// - The deck is identified by comparing the draw pile with the deck-back sprites.
final class Parser: @unchecked Sendable {  // immutable after init
    let assets: GameAssets

    // Corner patch compared against card sprites, in 2x sprite pixels.
    private let patchX0 = 2, patchY0 = 2, patchW = 40, patchH = 62
    private let margin = 10  // search range around the estimated corner, sprite pixels
    private struct Template { let card: Card; let atlas: Int; let pix: [Float] }
    private var templates: [Template] = []
    private struct BackTemplate { let name: String; let grid: [Float] }
    private var backTemplates: [BackTemplate] = []
    private let backGridW = 6, backGridH = 8

    init(assets: GameAssets) {
        self.assets = assets
        for atlas in 0..<assets.deckAtlases.count {
            for suit in Suit.allCases {
                for rank in 2...14 {
                    let img = assets.cardImage(atlas: atlas, suitRow: suit.atlasRow, rankCol: rank - 2)
                    var pix = [Float](repeating: 0, count: patchW * patchH * 3)
                    for y in 0..<patchH {
                        for x in 0..<patchW {
                            let p = img.px(patchX0 + x, patchY0 + y)
                            let i = (y * patchW + x) * 3
                            pix[i] = Float(p.r) / 255; pix[i + 1] = Float(p.g) / 255; pix[i + 2] = Float(p.b) / 255
                        }
                    }
                    templates.append(Template(card: Card(rank: rank, suit: suit), atlas: atlas, pix: pix))
                }
            }
        }
        for b in GameAssets.backs {
            let cell = assets.enhancerCell(b.x, b.y)
            backTemplates.append(BackTemplate(name: b.name, grid: gridMeans(cell, CGRect(x: 0, y: 0, width: cell.width, height: cell.height))))
        }
    }

    func parse(_ img: RGBAImage) -> ParseResult {
        var res = ParseResult()
        res.imageSize = CGSize(width: img.width, height: img.height)
        let W = Double(img.width), H = Double(img.height)
        let texts = OCR.recognize(img.cgImage())
        res.debug.append("ocr: " + texts.map(\.description).joined(separator: " | "))

        // --- text anchors ---
        let fractions = texts.filter { $0.fraction != nil }
        res.consumableAnchor = fractions.filter { $0.midY < 0.45 * H && $0.midX > 0.5 * W }.max { $0.midX < $1.midX }?.rect
        let bottom = fractions.filter { $0.midY > 0.7 * H }.sorted { $0.midX < $1.midX }
        var handLabel: TextBox?, deckLabel: TextBox?
        if bottom.count >= 2 { handLabel = bottom[bottom.count - 2]; deckLabel = bottom.last }
        else if let only = bottom.first { if only.midX > 0.8 * W { deckLabel = only } else { handLabel = only } }
        if let d = deckLabel?.fraction { res.state.deckCount = [d.0, d.1] }
        var handCount: Int?
        if let h = handLabel?.fraction { handCount = h.0; res.state.handLimit = h.1 }
        res.state.discards = numberBelow(label: "discard", texts)
        res.state.hands = numberBelow(label: "hand", texts)
        if res.consumableAnchor == nil { res.state.warnings.append("consumable counter not found") }
        if res.state.discards == nil { res.state.warnings.append("discards not read") }

        // --- hand ---
        let (hand, cardH) = readHand(img, label: handLabel, count: handCount, debug: &res.debug)
        res.state.hand = hand
        if let n = handCount, n != hand.count {
            res.state.warnings.append("read \(hand.count) cards but the label says \(n)")
        }

        // --- deck back ---
        if let dl = deckLabel {
            res.state.deck = readDeck(img, label: dl, cardH: cardH, debug: &res.debug)
        }

        // --- remaining cards ---
        if let table = readTable(img, texts: texts, debug: &res.debug) {
            var rem: [String: Int] = [:]
            for (card, n) in table where n > 0 { rem[card.code] = n }
            res.state.remaining = rem
            res.state.remainingSource = "table"
            let total = table.values.reduce(0, +)
            if let dc = res.state.deckCount, dc[0] != total {
                res.state.warnings.append("table holds \(total) cards but the deck counter says \(dc[0])")
            }
        } else if let full = fullDeck(res.state.deck), let dc = res.state.deckCount,
                  dc[1] == full.values.reduce(0, +), dc[0] + hand.count == dc[1] {
            // Nothing played or discarded yet: the pile is the full deck minus the hand.
            var rem = full
            for c in hand { rem[c.code, default: 0] -= 1 }
            res.state.remaining = rem.filter { $0.value > 0 }
            res.state.remainingSource = "inferred"
        } else {
            res.state.warnings.append("remaining cards unknown (hover the deck to show its table)")
        }
        return res
    }

    // MARK: - Text helpers

    /// The integer drawn under a label such as "Discards" (the label text itself is matched loosely).
    private func numberBelow(label: String, _ texts: [TextBox]) -> Int? {
        guard let l = texts.first(where: { $0.text.lowercased().hasPrefix(label) }) else { return nil }
        let cands = texts.filter {
            $0.midY > l.rect.maxY && $0.midY < l.rect.maxY + 4 * l.rect.height
                && abs($0.midX - l.midX) < l.rect.width * 0.75
        }.sorted { $0.midY < $1.midY }
        for c in cands {
            let digits = c.text.filter(\.isNumber)
            if !digits.isEmpty, digits.count == c.text.count, let v = Int(digits) { return v }
        }
        return nil
    }

    // MARK: - Hand

    private func isBorderGray(_ p: (r: Int, g: Int, b: Int, a: Int)) -> Bool {
        let mx = max(p.r, p.g, p.b), mn = min(p.r, p.g, p.b)
        return !Pixel.isWhite(p) && mx - mn < 45 && (p.r + p.g + p.b) / 3 > 135
    }

    private struct Line { var x: Double; var y: Double; var angle: Double; var up: Int; var down: Int
        var length: Int { up + down } }

    /// Follows a near-vertical grey line through (x0, y0) at `angle` (radians from vertical).
    private func trace(_ img: RGBAImage, _ x0: Int, _ y0: Int, _ angle: Double) -> (up: Int, down: Int) {
        let sx = sin(angle)
        func run(_ dir: Int) -> Int {
            var t = 0, gap = 0, last = 0
            while gap <= 3 {
                t += 1
                let y = y0 + dir * t
                let x = Int((Double(x0) + Double(dir * t) * sx).rounded())
                guard img.inside(x, y) else { break }
                if isBorderGray(img.px(x, y)) || (img.inside(x - 1, y) && isBorderGray(img.px(x - 1, y)))
                    || (img.inside(x + 1, y) && isBorderGray(img.px(x + 1, y))) {
                    gap = 0; last = t
                } else { gap += 1 }
            }
            return last
        }
        return (run(-1), run(1))
    }

    private func readHand(_ img: RGBAImage, label: TextBox?, count: Int?, debug: inout [String]) -> ([Card], Double) {
        let W = img.width, H = img.height
        // Search region: above the "8/8" label.
        let cx = label.map { Int($0.midX) } ?? W / 2
        let x0 = max(0, cx - W / 3), x1 = min(W, cx + W / 3)
        let yBottom = label.map { Int($0.rect.minY) } ?? Int(Double(H) * 0.95)
        let yTop = max(0, yBottom - Int(Double(H) * 0.32))

        // Rows holding card faces: the longest block of rows with enough white, nearest the label.
        var rowWhite = [Bool](repeating: false, count: H)
        for y in yTop..<yBottom {
            var n = 0
            for x in stride(from: x0, to: x1, by: 2) where Pixel.isWhite(img.px(x, y)) { n += 1 }
            rowWhite[y] = Double(n) > 0.12 * Double((x1 - x0) / 2)
        }
        var bandEnd = -1, bandStart = -1
        var y = yBottom - 1
        while y >= yTop && !rowWhite[y] { y -= 1 }
        bandEnd = y
        while y >= yTop && (rowWhite[y] || (y > yTop + 3 && rowWhite[y - 3])) { y -= 1 }
        bandStart = y + 1
        guard bandEnd - bandStart > 20 else { debug.append("hand: no card band"); return ([], 0) }
        let band = bandEnd - bandStart
        let yMid = (bandStart + bandEnd) / 2
        debug.append("hand: band y \(bandStart)-\(bandEnd)")

        // Long grey lines crossing the middle row: card borders.
        var lines: [Line] = []
        let angles = stride(from: -0.16, through: 0.1601, by: 0.01).map { $0 }
        for x in x0..<x1 where isBorderGray(img.px(x, yMid)) {
            var best: Line?
            for a in angles {
                let t = trace(img, x, yMid, a)
                if best == nil || t.up + t.down > best!.length {
                    best = Line(x: Double(x), y: Double(yMid), angle: a, up: t.up, down: t.down)
                }
            }
            if let b = best, Double(b.length) > 0.45 * Double(band) { lines.append(b) }
        }
        // Merge neighbours (a border is 2-4 px wide): keep the longest of each cluster.
        var merged: [Line] = []
        for l in lines {
            if let last = merged.last, l.x - last.x < 6 {
                if l.length > last.length { merged[merged.count - 1] = l }
            } else { merged.append(l) }
        }
        guard !merged.isEmpty else { debug.append("hand: no card borders"); return ([], 0) }
        let lengths = merged.map(\.length).sorted()
        let cardLen = Double(lengths[lengths.count * 3 / 4])
        let edges = merged.filter { Double($0.length) > 0.75 * cardLen }
        // The traced border runs the card's full height (sprite rows 2...187).
        var scale = cardLen / 186

        func match(_ e: Line, _ scale: Double) -> (card: Card, score: Float, second: Float)? {
            let a = e.angle
            let vAxis = (sin(a), cos(a)), uAxis = (cos(a), -sin(a))
            let top = (e.x - Double(e.up) * sin(a), e.y - Double(e.up))
            // Sprite origin: the border's top end sits ~3 px right of and ~2 px below it.
            let ox = top.0 - scale * (3 * uAxis.0 + 2 * vAxis.0)
            let oy = top.1 - scale * (3 * uAxis.1 + 2 * vAxis.1)
            return matchCorner(img, origin: (ox, oy), u: uAxis, v: vAxis, scale: scale)
        }
        // The length estimate is only good to a few percent: refine it on one card.
        if !edges.isEmpty {
            let probe = edges[(edges.count - 1) / 2]
            var best: (Float, Double) = (.infinity, scale)
            for m in stride(from: 0.92, through: 1.0801, by: 0.02) {
                if let r = match(probe, scale * m), r.score < best.0 { best = (r.score, scale * m) }
            }
            scale = best.1
        }
        debug.append("hand: \(edges.count) borders, card height ≈ \(Int(scale * Double(GameAssets.cellH))) px")

        var found: [(card: Card, score: Float, second: Float, x: Double)] = []
        for e in edges {
            let a = e.angle
            if let m = match(e, scale) {
                found.append((m.card, m.score, m.second, e.x))
                debug.append(String(format: "  x=%.0f angle=%.2f len=%d -> %@ score=%.4f next=%.4f",
                                    e.x, a, e.length, m.card.code, m.score, m.second))
            }
        }
        // A right-hand border (of the last card) matches nothing well: drop the worst extras.
        var keep = found.filter { $0.score < 0.03 }
        if let n = count, keep.count > n {
            keep = Array(keep.sorted { $0.score < $1.score }.prefix(n)).sorted { $0.x < $1.x }
        }
        return (keep.map(\.card), scale * Double(GameAssets.cellH))
    }

    /// Samples the straightened corner around `origin` and returns the best-matching card.
    private func matchCorner(_ img: RGBAImage, origin: (Double, Double), u: (Double, Double), v: (Double, Double),
                             scale: Double) -> (card: Card, score: Float, second: Float)? {
        let sw = patchW + 2 * margin, sh = patchH + 2 * margin
        var patch = [Float](repeating: 0, count: sw * sh * 3)
        for j in 0..<sh {
            for i in 0..<sw {
                let su = Double(patchX0 - margin + i) + 0.5, sv = Double(patchY0 - margin + j) + 0.5
                let x = origin.0 + scale * (su * u.0 + sv * v.0)
                let y = origin.1 + scale * (su * u.1 + sv * v.1)
                let p = img.sample(x - 0.5, y - 0.5)
                let k = (j * sw + i) * 3
                patch[k] = Float(p.0 / 255); patch[k + 1] = Float(p.1 / 255); patch[k + 2] = Float(p.2 / 255)
            }
        }
        let n = Float(patchW * patchH * 3)
        func ssd(_ t: [Float], _ dx: Int, _ dy: Int, limit: Float) -> Float {
            var s: Float = 0
            t.withUnsafeBufferPointer { tp in
                patch.withUnsafeBufferPointer { pp in
                    for y in 0..<patchH {
                        let prow = ((y + dy) * sw + dx) * 3, trow = y * patchW * 3
                        for k in 0..<(patchW * 3) {
                            let d = tp[trow + k] - pp[prow + k]
                            s += d * d
                        }
                        if s > limit { return }
                    }
                }
            }
            return s
        }
        // Coarse search (step 2) for every template, then refine the best few at step 1.
        var scored: [(idx: Int, s: Float, dx: Int, dy: Int)] = []
        for (ti, t) in templates.enumerated() {
            var best: (Float, Int, Int) = (.infinity, 0, 0)
            for dy in stride(from: 0, through: 2 * margin, by: 2) {
                for dx in stride(from: 0, through: 2 * margin, by: 2) {
                    let s = ssd(t.pix, dx, dy, limit: best.0)
                    if s < best.0 { best = (s, dx, dy) }
                }
            }
            scored.append((ti, best.0, best.1, best.2))
        }
        scored.sort { $0.s < $1.s }
        var refined: [(card: Card, s: Float)] = []
        for c in scored.prefix(8) {
            var best = c.s
            for dy in max(0, c.dy - 1)...min(2 * margin, c.dy + 1) {
                for dx in max(0, c.dx - 1)...min(2 * margin, c.dx + 1) {
                    best = min(best, ssd(templates[c.idx].pix, dx, dy, limit: best))
                }
            }
            refined.append((templates[c.idx].card, best / n))
        }
        refined.sort { $0.s < $1.s }
        guard let first = refined.first else { return nil }
        let second = refined.first { $0.card != first.card }?.s ?? .infinity
        return (first.card, first.s, second)
    }

    // MARK: - Deck back

    private func gridMeans(_ img: RGBAImage, _ r: CGRect) -> [Float] {
        var out: [Float] = []
        let inset = 0.08
        let rx = r.minX + r.width * inset, ry = r.minY + r.height * inset
        let rw = r.width * (1 - 2 * inset), rh = r.height * (1 - 2 * inset)
        for gy in 0..<backGridH {
            for gx in 0..<backGridW {
                var s = [0.0, 0.0, 0.0], n = 0.0
                let cx0 = Int(rx + rw * Double(gx) / Double(backGridW)), cx1 = Int(rx + rw * Double(gx + 1) / Double(backGridW))
                let cy0 = Int(ry + rh * Double(gy) / Double(backGridH)), cy1 = Int(ry + rh * Double(gy + 1) / Double(backGridH))
                for y in cy0..<max(cy1, cy0 + 1) {
                    for x in cx0..<max(cx1, cx0 + 1) where img.inside(x, y) {
                        let p = img.px(x, y)
                        s[0] += Double(p.r); s[1] += Double(p.g); s[2] += Double(p.b); n += 1
                    }
                }
                for c in 0..<3 { out.append(Float(s[c] / max(n, 1) / 255)) }
            }
        }
        return out
    }

    private func readDeck(_ img: RGBAImage, label: TextBox, cardH: Double, debug: inout [String]) -> String? {
        let h = cardH > 0 ? cardH : label.rect.height * 10
        let rx0 = max(0, Int(label.midX - 0.75 * h)), rx1 = min(img.width, Int(label.midX + 0.75 * h))
        let ry0 = max(0, Int(label.rect.minY - 1.5 * h)), ry1 = Int(label.rect.minY)
        // Flood-fill the pile's white border, starting from the first white pixel above the label.
        var seed: (Int, Int)?
        for y in stride(from: ry1 - 1, through: ry0, by: -1) {
            for dx in stride(from: 0, through: Int(0.3 * h), by: 2) {
                for x in [Int(label.midX) - dx, Int(label.midX) + dx] where img.inside(x, y) && Pixel.isWhite(img.px(x, y)) {
                    seed = (x, y); break
                }
                if seed != nil { break }
            }
            if seed != nil { break }
        }
        guard let s = seed else { debug.append("deck: pile not found"); return nil }
        var seen = Set<Int>(), stack = [s]
        var minX = s.0, maxX = s.0, minY = s.1, maxY = s.1
        while let (x, y) = stack.popLast() {
            guard x >= rx0, x < rx1, y >= ry0, y < ry1 else { continue }
            let key = y * img.width + x
            if seen.contains(key) || !Pixel.isWhite(img.px(x, y)) { continue }
            seen.insert(key)
            minX = min(minX, x); maxX = max(maxX, x); minY = min(minY, y); maxY = max(maxY, y)
            stack.append((x + 1, y)); stack.append((x - 1, y)); stack.append((x, y + 1)); stack.append((x, y - 1))
        }
        let rect = CGRect(x: minX, y: minY, width: maxX - minX + 1, height: maxY - minY + 1)
        guard rect.width > 0.4 * h, rect.height > 0.6 * h else {
            debug.append("deck: pile box too small \(rect)"); return nil
        }
        let g = gridMeans(img, rect)
        var scores: [(String, Float)] = backTemplates.map { t in
            var s: Float = 0
            for i in 0..<g.count { let d = g[i] - t.grid[i]; s += d * d }
            return (t.name, s / Float(g.count))
        }
        scores.sort { $0.1 < $1.1 }
        debug.append("deck: pile \(rect), " + scores.prefix(3).map { String(format: "%@ %.4f", $0.0, $0.1) }.joined(separator: ", "))
        return scores.first?.0
    }

    // MARK: - View Deck table

    /// Reads the per-card counts of the View Deck popup, or nil if it isn't on screen.
    private func readTable(_ img: RGBAImage, texts: [TextBox], debug: inout [String]) -> [Card: Int]? {
        // The four suit totals: integers stacked in a column at the table's left.
        // Totals sit on grey pills; the "1"s of the grid sit on coloured bars, so check left of the text.
        let ints = texts.filter { t in
            guard Int(t.text) != nil, t.text.count <= 2 else { return false }
            let x = Int(t.rect.minX - 0.4 * t.rect.height), y = Int(t.midY)
            guard img.inside(x, y) else { return false }
            let p = img.px(x, y)
            return max(p.r, p.g, p.b) - min(p.r, p.g, p.b) < 35
        }
        // Bar of a row: the coloured run right of the totals, ending where the dark grey panel returns.
        // `maxGap` bridges the dark text shadows inside a bar but not the panel margin after it.
        func bar(y: Int, from x0: Int, maxSkip: Int, maxGap: Int) -> (start: Int, end: Int)? {
            // Bars are coloured; the pills, panel and borders around them are near-grey (saturation
            // <= ~24). The dark clubs bar is the least saturated (~34 measured), hence 28.
            func coloured(_ x: Int) -> Bool {
                let p = img.px(x, y)
                return max(p.r, p.g, p.b) - min(p.r, p.g, p.b) >= 28
            }
            guard y >= 0, y < img.height else { return nil }
            var x = max(0, x0)
            while x + 3 < img.width && !(coloured(x) && coloured(x + 1) && coloured(x + 2)) {
                x += 1
                if x - x0 > maxSkip { return nil }
            }
            // A real bar has the grey pill/panel before it and the panel after it.
            guard x > x0 + 1 else { return nil }
            let start = x
            // Along the bar: its own colour (dim "0" digits are close to it) or a white digit.
            let c = img.px(min(start + 3, img.width - 1), y)
            func inBar(_ x: Int) -> Bool {
                let p = img.px(x, y)
                return Pixel.isWhite(p) || abs(p.r - c.r) + abs(p.g - c.g) + abs(p.b - c.b) < 70
            }
            var end = start, miss = 0
            while x < img.width && miss <= maxGap {
                if inBar(x) { end = x; miss = 0 } else { miss += 1 }
                x += 1
            }
            return miss > maxGap ? (start, end) : nil
        }
        // OCR often drops single-digit totals, so two aligned totals fix the spacing; bars confirm rows.
        var found: (ys: [Int], totals: [Int?], x: Int)?
        for a in ints.sorted(by: { $0.rect.minX < $1.rect.minX }) {
            let col = ints.filter { abs($0.rect.maxX - a.rect.maxX) < a.rect.height * 0.8 }.sorted { $0.midY < $1.midY }
            guard col.count >= 2 else { continue }
            let gaps = (0..<(col.count - 1)).map { col[$0 + 1].midY - col[$0].midY }
            let g = gaps.min()!
            guard g > a.rect.height * 1.1,
                  gaps.allSatisfy({ abs($0 / g - ($0 / g).rounded()) < 0.2 && ($0 / g).rounded() <= 3 }) else { continue }
            let x0 = Int(col.map(\.rect.maxX).max()!) + 2
            var ok: [Int] = []
            for k in -3...6 {
                let y = Int(col[0].midY + Double(k) * g)
                if let r = bar(y: y, from: x0, maxSkip: Int(2 * g), maxGap: max(3, Int(0.18 * g))),
                   Double(r.end - r.start) > 5 * g {
                    ok.append(y)
                    if ok.count == 4 { break }
                } else { ok = [] }
            }
            guard ok.count == 4 else { continue }
            let totals: [Int?] = ok.map { y in col.first { abs($0.midY - Double(y)) < g / 3 }.flatMap { Int($0.text) } }
            found = (ok, totals, x0)
            break
        }
        guard let rows = found else { debug.append("table: not on screen"); return nil }
        let rowGap = Double(rows.ys[3] - rows.ys[0]) / 3

        // All four bars span the same columns: take the widest reading.
        let spans = rows.ys.compactMap { bar(y: $0, from: rows.x, maxSkip: Int(2 * rowGap), maxGap: max(3, Int(0.18 * rowGap))) }
        guard spans.count == 4 else { debug.append("table: bars not found"); return nil }
        let start = spans.map(\.start).min()!, end = spans.map(\.end).max()!
        var counts: [Card: Int] = [:]
        for si in 0..<4 {
            let y = rows.ys[si]
            let cellW = Double(end - start + 1) / 13
            debug.append("table: row \(si) y=\(y) bar \(start)-\(end)")
            guard cellW > 3 else { debug.append("table: bar not found"); return nil }
            var rowSum = 0
            for col in 0..<13 {
                let rank = 14 - col
                let cx = Double(start) + (Double(col) + 0.5) * cellW
                let hx = Int(0.32 * cellW), hy = Int(0.32 * rowGap)
                var bright = 0
                for yy in (y - hy)...(y + hy) {
                    for xx in (Int(cx) - hx)...(Int(cx) + hx) where img.inside(xx, yy) {
                        let p = img.px(xx, yy)
                        if p.r >= 200 && p.g >= 200 && p.b >= 200 { bright += 1 }
                    }
                }
                var n = 0
                if bright >= max(4, (2 * hx + 1) * (2 * hy + 1) / 40) {
                    n = 1
                    // A count above 1 (duplicates) is taken from OCR when it read one.
                    if let t = texts.first(where: { abs($0.midX - cx) < cellW / 2 && abs($0.midY - Double(y)) < rowGap / 2 }),
                       let v = Int(t.text), v > 0 { n = v }
                }
                counts[Card(rank: rank, suit: Suit(rawValue: si)!)] = n
                rowSum += n
            }
            if let total = rows.totals[si], total != rowSum {
                debug.append("table: \(Suit(rawValue: si)!.letter) row reads \(rowSum), total says \(total)")
            }
        }
        debug.append("table: read")
        return counts
    }

    /// Starting deck contents for decks with a fixed composition.
    private func fullDeck(_ deck: String?) -> [String: Int]? {
        var d: [String: Int] = [:]
        switch deck {
        case "Erratic", nil: return nil
        case "Abandoned":
            for s in Suit.allCases { for r in 2...14 where !(11...13).contains(r) { d[Card(rank: r, suit: s).code] = 1 } }
        case "Checkered":
            for r in 2...14 { d[Card(rank: r, suit: .spades).code] = 2; d[Card(rank: r, suit: .hearts).code] = 2 }
        default:
            for s in Suit.allCases { for r in 2...14 { d[Card(rank: r, suit: s).code] = 1 } }
        }
        return d
    }
}
