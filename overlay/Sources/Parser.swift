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

    private let digits: DigitReader?

    init(assets: GameAssets) {
        self.assets = assets
        digits = DigitReader(fontPath: assets.fontPath)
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
        var tLast = Date(), times: [String] = []
        func lap(_ name: String) { times.append(String(format: "%@ %.3f", name, Date().timeIntervalSince(tLast))); tLast = Date() }
        let texts = OCR.recognize(img.cgImage())
        lap("ocr")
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
        res.state.discards = numberBelow(label: "discards", texts, img, debug: &res.debug)
        res.state.hands = numberBelow(label: "hands", texts, img, debug: &res.debug)
        if res.consumableAnchor == nil { res.state.warnings.append("consumable counter not found") }
        if res.state.discards == nil { res.state.warnings.append("discards not read") }

        // --- hand ---
        lap("numbers")
        let (hand, cardH) = readHand(img, label: handLabel, count: handCount, debug: &res.debug)
        lap("hand")
        res.state.hand = hand
        if let n = handCount, n != hand.count {
            res.state.warnings.append("read \(hand.count) cards but the label says \(n)")
        }

        // --- deck back ---
        if let dl = deckLabel {
            res.state.deck = readDeck(img, label: dl, cardH: cardH, debug: &res.debug)
        }
        lap("deck")
        if res.state.deck == nil { res.state.warnings.append("deck not recognised") }

        // --- remaining cards ---
        let handTop = Int(handLabel.map { $0.rect.minY - 1.2 * max(cardH, 1) } ?? 0.75 * H)
        let tableRead = readTable(img, above: handTop, cardH: cardH, debug: &res.debug)
        lap("table")
        if let table = tableRead {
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
        res.debug.append("time: " + times.joined(separator: ", "))
        return res
    }

    // MARK: - Text helpers

    /// The integer drawn under a label such as "Discards" (the label text itself is matched loosely).
    private func numberBelow(label: String, _ texts: [TextBox], _ img: RGBAImage, debug: inout [String]) -> Int? {
        // The counter label ("Discards", not the "Discard" button), matched loosely: OCR may drop a letter.
        guard let l = texts.first(where: { $0.text.lowercased() == label })
                ?? texts.first(where: { $0.text.lowercased().hasPrefix(String(label.dropLast())) && $0.rect.width > 0 })
        else { return nil }
        // The number sits in a box under the label: read its glyphs with the game font.
        let h = l.rect.height
        let box = CGRect(x: l.rect.minX - 0.1 * l.rect.width, y: l.rect.maxY - 0.15 * h,
                         width: 1.2 * l.rect.width, height: 2.9 * h)
        if let v = digits?.read(img, in: box) { return v }
        debug.append("\(label): font match failed, trying OCR")
        let cands = texts.filter {
            $0.midY > l.rect.maxY && $0.midY < l.rect.maxY + 4 * h && abs($0.midX - l.midX) < l.rect.width * 0.75
        }.sorted { $0.midY < $1.midY }
        for c in cands {
            let t = c.text.replacingOccurrences(of: "Ч", with: "4")
            let digits = t.filter(\.isNumber)
            if !digits.isEmpty, digits.count == t.count, let v = Int(digits) { return v }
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
            let mults = Array(stride(from: 0.92, through: 1.0801, by: 0.02))
            var scores = [Float](repeating: .infinity, count: mults.count)
            let s0 = scale
            scores.withUnsafeMutableBufferPointer { out in
                let out = out
                DispatchQueue.concurrentPerform(iterations: mults.count) { i in
                    out[i] = match(probe, s0 * mults[i])?.score ?? .infinity
                }
            }
            if let i = scores.indices.min(by: { scores[$0] < scores[$1] }) { scale = s0 * mults[i] }
        }
        debug.append("hand: \(edges.count) borders, card height ≈ \(Int(scale * Double(GameAssets.cellH))) px")

        var results = [(card: Card, score: Float, second: Float)?](repeating: nil, count: edges.count)
        let sc = scale
        results.withUnsafeMutableBufferPointer { out in
            let out = out
            DispatchQueue.concurrentPerform(iterations: edges.count) { i in out[i] = match(edges[i], sc) }
        }
        var found: [(card: Card, score: Float, second: Float, x: Double)] = []
        for (e, m) in zip(edges, results) {
            let a = e.angle
            if let m {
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
        // Only the best `keepN` templates are refined, so a template is dropped as soon as it can't
        // beat the current keepN-th best (the same result, far fewer sums).
        let keepN = 8
        var scored: [(idx: Int, s: Float, dx: Int, dy: Int)] = []
        var cutoff = Float.infinity
        for (ti, t) in templates.enumerated() {
            var best: (Float, Int, Int) = (.infinity, 0, 0)
            for dy in stride(from: 0, through: 2 * margin, by: 2) {
                for dx in stride(from: 0, through: 2 * margin, by: 2) {
                    let s = ssd(t.pix, dx, dy, limit: min(best.0, cutoff))
                    if s < best.0 { best = (s, dx, dy) }
                }
            }
            guard best.0 < cutoff else { continue }
            scored.append((ti, best.0, best.1, best.2))
            if scored.count >= keepN {
                scored.sort { $0.s < $1.s }
                scored.removeLast(scored.count - keepN)
                cutoff = scored[keepN - 1].s
            }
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
        // The pile's top card sits just above the counter label. Slide every deck back over that area
        // (positions and sizes) and keep the best fit. Cells are compared as 6x8 colour means, and the
        // worst quarter of cells is ignored: hovering the pile covers its middle with "View Deck".
        let h = cardH > 0 ? cardH : label.rect.height * 9
        let rx0 = max(0, Int(label.midX - 0.9 * h)), rx1 = min(img.width, Int(label.midX + 0.9 * h))
        let ry0 = max(0, Int(label.rect.minY - 1.7 * h)), ry1 = max(ry0 + 1, Int(label.rect.minY))
        let rw = rx1 - rx0, rh = ry1 - ry0
        guard rw > 10, rh > 10 else { return nil }
        // Summed-area table per channel.
        var sat = [[Double]](repeating: [Double](repeating: 0, count: (rw + 1) * (rh + 1)), count: 3)
        for y in 0..<rh {
            var row = [0.0, 0.0, 0.0]
            for x in 0..<rw {
                let p = img.px(rx0 + x, ry0 + y)
                row[0] += Double(p.r); row[1] += Double(p.g); row[2] += Double(p.b)
                for c in 0..<3 { sat[c][(y + 1) * (rw + 1) + x + 1] = sat[c][y * (rw + 1) + x + 1] + row[c] }
            }
        }
        func mean(_ c: Int, _ x0: Int, _ y0: Int, _ x1: Int, _ y1: Int) -> Float {
            let W = rw + 1
            let s = sat[c][y1 * W + x1] - sat[c][y0 * W + x1] - sat[c][y1 * W + x0] + sat[c][y0 * W + x0]
            return Float(s / Double(max(1, (x1 - x0) * (y1 - y0))) / 255)
        }
        let aspect = Double(GameAssets.cellW) / Double(GameAssets.cellH), inset = 0.08
        let nCells = backGridW * backGridH, keep = nCells * 3 / 4
        // Best (score, template) for a card of height `ch` centred at `cx` (region coords) with bottom at `by`.
        func score(_ cx: Double, _ by: Double, _ ch: Double) -> (Float, Int)? {
            let cw = ch * aspect
            let x = cx - cw / 2 + cw * inset, y = by - ch + ch * inset
            let w = cw * (1 - 2 * inset), hh = ch * (1 - 2 * inset)
            guard x >= 0, y >= 0, x + w <= Double(rw), y + hh <= Double(rh) else { return nil }
            var g = [Float](repeating: 0, count: nCells * 3)
            for gy in 0..<backGridH {
                let y0 = Int(y + hh * Double(gy) / Double(backGridH)), y1 = max(y0 + 1, Int(y + hh * Double(gy + 1) / Double(backGridH)))
                for gx in 0..<backGridW {
                    let x0 = Int(x + w * Double(gx) / Double(backGridW)), x1 = max(x0 + 1, Int(x + w * Double(gx + 1) / Double(backGridW)))
                    for c in 0..<3 { g[(gy * backGridW + gx) * 3 + c] = mean(c, x0, y0, x1, y1) }
                }
            }
            var best: (Float, Int) = (.infinity, -1)
            var errs = [Float](repeating: 0, count: nCells)
            for (ti, t) in backTemplates.enumerated() {
                for i in 0..<nCells {
                    var e: Float = 0
                    for c in 0..<3 { let d = g[i * 3 + c] - t.grid[i * 3 + c]; e += d * d }
                    errs[i] = e
                }
                errs.sort()
                var s: Float = 0
                for i in 0..<keep { s += errs[i] }
                s /= Float(keep * 3)
                if s < best.0 { best = (s, ti) }
            }
            return best
        }
        let lx = label.midX - Double(rx0), ly = label.rect.minY - Double(ry0)
        var best: (s: Float, t: Int, cx: Double, by: Double, ch: Double) = (.infinity, -1, 0, 0, 0)
        let coarse = max(2.0, h / 60)
        let sizes = Array(stride(from: 0.8 * h, through: 1.15 * h, by: 0.05 * h))
        var perSize = [(s: Float, t: Int, cx: Double, by: Double, ch: Double)](repeating: (.infinity, -1, 0, 0, 0), count: sizes.count)
        perSize.withUnsafeMutableBufferPointer { out in
            let out = out
            DispatchQueue.concurrentPerform(iterations: sizes.count) { k in
                let ch = sizes[k]
                for cx in stride(from: lx - 0.3 * h, through: lx + 0.3 * h, by: coarse) {
                    for by in stride(from: ly - 0.6 * h, through: ly, by: coarse) {
                        if let r = score(cx, by, ch), r.0 < out[k].s { out[k] = (r.0, r.1, cx, by, ch) }
                    }
                }
            }
        }
        for r in perSize where r.s < best.s { best = r }
        guard best.t >= 0 else { debug.append("deck: pile not found"); return nil }
        let c0 = best
        for ch in stride(from: c0.ch - 0.04 * h, through: c0.ch + 0.04 * h, by: 0.01 * h) {
            for cx in stride(from: c0.cx - coarse, through: c0.cx + coarse, by: 1) {
                for by in stride(from: c0.by - coarse, through: c0.by + coarse, by: 1) {
                    if let r = score(cx, by, ch), r.0 < best.s { best = (r.0, r.1, cx, by, ch) }
                }
            }
        }
        // Runner-up deck at the same place, for the log.
        let name = backTemplates[best.t].name
        debug.append(String(format: "deck: pile at (%.0f,%.0f) h %.0f (card h %.0f) -> %@ %.4f",
                            best.cx + Double(rx0), best.by + Double(ry0), best.ch, h, name, best.s))
        // Correct matches score ~0.002-0.01; far above that the pile is covered or isn't a known back.
        guard name != "Locked", best.s < 0.02 else { return nil }
        return name
    }

    // MARK: - View Deck table

    /// Reads the per-card counts of the View Deck popup, or nil if it isn't on screen.
    ///
    /// Found from pixels alone: four coloured bars of equal span, evenly spaced, each with the dark
    /// panel on both ends. Every cell's count and every suit total is then read with the game font.
    private func readTable(_ img: RGBAImage, above yLimit: Int, cardH: Double, debug: inout [String]) -> [Card: Int]? {
        func sat(_ p: (r: Int, g: Int, b: Int, a: Int)) -> Int { max(p.r, p.g, p.b) - min(p.r, p.g, p.b) }
        let minLen = Int(1.4 * max(cardH, Double(img.height) / 8))
        // The longest bar-like run of row y: coloured or white (digit) pixels, broken only by grey
        // stretches (the panel) longer than `maxGap`, with grey panel pixels on both ends.
        let maxGap = max(3, Int(max(cardH, Double(img.height) / 8) / 32))   // shorter than bar-to-border
        func run(_ y: Int) -> (start: Int, end: Int)? {
            var best: (Int, Int)?
            var x = 1
            while x < img.width - 3 {
                let p = img.px(x, y)
                guard sat(p) >= 28, sat(img.px(x - 1, y)) < 28 else { x += 1; continue }
                let start = x
                var end = x, miss = 0
                while x < img.width && miss <= maxGap {
                    let q = img.px(x, y)
                    if sat(q) >= 28 || Pixel.isWhite(q) { end = x; miss = 0 } else { miss += 1 }
                    x += 1
                }
                // Grey panel right after the end.
                let after = img.px(min(img.width - 1, end + 2), y)
                if end - start >= minLen, sat(after) < 28, end - start > (best.map { $0.1 - $0.0 } ?? 0) {
                    best = (start, end)
                }
                x = max(x, end + 1)
            }
            return best
        }
        // Rows with a bar, grouped into bands of consecutive rows with about the same span.
        // Rows of one bar share its colour; the darker drop shadow under a bar starts a new band.
        func colour(_ y: Int, _ r: (start: Int, end: Int)) -> [Int] {
            var ch: [[Int]] = [[], [], []]
            for k in 1...24 {
                let p = img.px(r.start + (r.end - r.start) * k / 25, y)
                if Pixel.isWhite(p) { continue }
                ch[0].append(p.r); ch[1].append(p.g); ch[2].append(p.b)
            }
            return ch.map { $0.isEmpty ? 255 : $0.sorted()[$0.count / 2] }
        }
        var bands: [(y0: Int, y1: Int, starts: [Int], ends: [Int], col: [Int])] = []
        for y in stride(from: 2, to: max(3, min(img.height - 2, yLimit)), by: 2) {
            if let dy = ProcessInfo.processInfo.environment["TABLE_DEBUG_Y"].flatMap(Int.init), abs(dy - y) <= 1 {
                var segs: [String] = []
                var x = 0, prev = -1
                while x < img.width {
                    let q = img.px(x, y)
                    let k = Pixel.isWhite(q) ? 2 : (sat(q) >= 28 ? 1 : 0)
                    if k != prev { segs.append("\(x):\(["g", "c", "w"][k])(\(q.r),\(q.g),\(q.b))"); prev = k }
                    x += 1
                }
                print("row \(y): " + segs.joined(separator: " "))
            }
            guard let r = run(y) else { continue }
            let c = colour(y, r)
            if var last = bands.last, y - last.y1 <= 4,
               abs(r.start - last.starts.sorted()[last.starts.count / 2]) < minLen / 20,
               abs(r.end - last.ends.sorted()[last.ends.count / 2]) < minLen / 20,
               abs(c[0] - last.col[0]) + abs(c[1] - last.col[1]) + abs(c[2] - last.col[2]) < 45 {
                last.y1 = y; last.starts.append(r.start); last.ends.append(r.end)
                bands[bands.count - 1] = last
            } else {
                bands.append((y, y, [r.start], [r.end], c))
            }
        }
        func med(_ a: [Int]) -> Int { a.sorted()[a.count / 2] }
        let cands = bands.filter { $0.y1 - $0.y0 >= max(6, Int(cardH / 20)) }
        // Four evenly spaced bands with the same span.
        var rows: [(y: Int, h: Int)]?
        var span = (0, 0)
        if cands.count >= 4 {
            search: for i in 0...(cands.count - 4) {
                let q = Array(cands[i..<(i + 4)])
                // Spacing from the bar tops: a dark bar can lose its bottom rows to its shadow.
                let tops = q.map(\.y0)
                let gaps = (0..<3).map { tops[$0 + 1] - tops[$0] }
                let s0 = q.map { med($0.starts) }, e0 = q.map { $0.ends.max()! }
                let len = e0[0] - s0[0]
                guard gaps.max()! - gaps.min()! <= max(4, gaps.min()! / 8),
                      s0.max()! - s0.min()! <= len / 40 + 2, e0.max()! - e0.min()! <= len / 25 + 2 else { continue }
                let bh = q.map { $0.y1 - $0.y0 }.max()!
                rows = q.map { ($0.y0 + bh / 2, bh) }
                span = (s0.min()!, e0.max()!)
                break search
            }
        }
        guard let rows else {
            debug.append("table: not on screen; bands " + cands.map { "y\($0.y0)-\($0.y1) x\(med($0.starts))-\($0.ends.max()!)" }.joined(separator: ", "))
            return nil
        }
        let cellW = Double(span.1 - span.0 + 1) / 13
        let rowGap = Double(rows[3].y - rows[0].y) / 3
        debug.append("table: bars x \(span.0)-\(span.1), rows \(rows.map(\.y))")
        let white: ((r: Int, g: Int, b: Int, a: Int)) -> Bool = { $0.r >= 190 && $0.g >= 190 && $0.b >= 190 }
        var counts: [Card: Int] = [:]
        var fail = false
        for si in 0..<4 {
            let y = Double(rows[si].y), bh = max(Double(rows[si].h) + 6, 0.8 * rowGap)
            var rowSum = 0, cells: [String] = []
            for col in 0..<13 {
                let rect = CGRect(x: Double(span.0) + Double(col) * cellW + 0.08 * cellW, y: y - bh / 2,
                                  width: 0.84 * cellW, height: bh)
                // Zero counts are drawn dim, so a cell without white pixels holds none.
                var bright = 0
                for yy in Int(rect.minY)..<Int(rect.maxY) {
                    for xx in Int(rect.minX)..<Int(rect.maxX) where img.inside(xx, yy) && white(img.px(xx, yy)) { bright += 1 }
                }
                var n = 0
                if bright >= max(4, Int(rect.width * rect.height) / 60) {
                    if let v = digits?.read(img, in: rect, glyph: white), v > 0 { n = v }
                    else { n = 1; fail = true; cells.append("?") }
                }
                counts[Card(rank: 14 - col, suit: Suit(rawValue: si)!)] = n
                rowSum += n
            }
            // The suit total, on the grey pill left of the bar.
            let pill = CGRect(x: Double(span.0) - 1.9 * cellW, y: y - bh / 2, width: 1.75 * cellW, height: bh)
            let total = digits?.read(img, in: pill, glyph: white)
            debug.append("table: \(Suit(rawValue: si)!.letter) y=\(Int(y)) sum \(rowSum) total \(total.map(String.init) ?? "?")" + (cells.isEmpty ? "" : " unread cells"))
            if let t = total, t != rowSum { fail = true }
        }
        if fail { debug.append("table: some cells or totals disagree") }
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
