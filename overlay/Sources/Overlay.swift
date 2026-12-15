import AppKit

/// Where the overlay goes: under the consumables counter ("0/2"), right-aligned with it.
struct Placement {
    /// The counter's box in global screen points, origin top-left of the main display.
    let anchor: CGRect

    /// Converts a box in screenshot pixels to global points.
    init(pixelRect r: CGRect, shot: Shot) {
        let s = shot.frame.width / CGFloat(shot.image.width)
        anchor = CGRect(x: shot.frame.minX + r.minX * s, y: shot.frame.minY + r.minY * s,
                        width: r.width * s, height: r.height * s)
    }

    /// Where the counter usually is, relative to the game window (measured on a 16:10 full-screen game).
    static func guess(for shot: Shot) -> Placement { guess(frame: shot.frame) }

    /// `frame` in global points, origin top-left (a window, or a whole display).
    static func guess(frame f: CGRect) -> Placement {
        let h = 0.018 * f.height
        return Placement(anchor: CGRect(x: f.minX + 0.912 * f.width, y: f.minY + 0.297 * f.height,
                                        width: 0.023 * f.width, height: h))
    }

    init(anchor: CGRect) { self.anchor = anchor }
}

/// Borderless, click-through panel that floats over everything, full-screen games included.
final class OverlayWindow: NSPanel {
    private let label = OverlayView()
    private var dotsTimer: Timer?
    private var placement: Placement?
    var fontName: String?

    init() {
        super.init(contentRect: NSRect(x: 0, y: 0, width: 10, height: 10),
                   styleMask: [.borderless, .nonactivatingPanel], backing: .buffered, defer: false)
        level = .screenSaver
        collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary, .ignoresCycle]
        ignoresMouseEvents = true
        isOpaque = false
        backgroundColor = .clear
        hasShadow = false
        hidesOnDeactivate = false
        sharingType = Self.visibleInRecordings ? .readOnly : .none
        isReleasedWhenClosed = false
        contentView = label
    }

    /// Whether screen recorders (OBS, QuickTime, screenshots) can see the panel; remembered across launches.
    /// Our own captures never include it either way: they take the game window alone or exclude this app.
    static var visibleInRecordings: Bool {
        get { UserDefaults.standard.bool(forKey: "visibleInRecordings") }
        set { UserDefaults.standard.set(newValue, forKey: "visibleInRecordings") }
    }

    func setVisibleInRecordings(_ on: Bool) {
        Self.visibleInRecordings = on
        sharingType = on ? .readOnly : .none
    }

    override var canBecomeKey: Bool { false }
    override var canBecomeMain: Bool { false }

    var hasPlacement: Bool { placement != nil }

    func showThinking(_ p: Placement? = nil) {
        if let p { placement = p }
        var dots = 0
        stopDots()
        let render = { [weak self] in
            guard let self else { return }
            let text = "Thinking" + String(repeating: ".", count: dots)
            self.show([(text, .white)], sizingText: "Thinking...")
            dots = (dots + 1) % 4
        }
        render()
        dotsTimer = Timer.scheduledTimer(withTimeInterval: 0.3, repeats: true) { _ in render() }
    }

    func showRuns(_ runs: [(String, NSColor)], placement p: Placement?) {
        stopDots()
        if let p { placement = p }
        show(runs, sizingText: nil)
    }

    /// "DISCARD  7S 5S 2H  31.4% ±0.3": the action, its cards coloured by suit, and the win chance;
    /// runner-up discards follow on their own lines ("or ..."), columns aligned by tab stops.
    static func runs(for a: Advice, hand: [Card]) -> [(String, NSColor)] {
        let gold = NSColor(calibratedRed: 1.0, green: 0.82, blue: 0.35, alpha: 1)
        let grey = NSColor(calibratedWhite: 0.75, alpha: 1)
        let tabbed = !a.others.isEmpty
        var runs: [(String, NSColor)] = []
        func line(_ a: Advice, label: (String, NSColor)?) {
            if let label { runs.append((label.0 + (tabbed ? "\t" : "  "), label.1)) }
            for (i, k) in a.cards.enumerated() {
                if i > 0 { runs.append(("  ", .white)) }
                runs.append((hand[k].code, suitColor(hand[k].suit)))
            }
            if a.action == .discard && a.cards.isEmpty { runs.append(("nothing", .white)) }
            if let n = a.note { runs.append(((runs.isEmpty ? "" : "  ") + n, .white)) }
            if let p = a.probability {
                let pct = p >= 0.9995 || p == 0 ? String(format: "%.0f%%", p * 100) : String(format: "%.1f%%", p * 100)
                runs.append(((tabbed ? "\t" : "   ") + pct, .white))
                if let se = a.stdError { runs.append((String(format: " ±%.1f", se * 100), grey)) }
            }
        }
        switch a.action {
        case .play: line(a, label: ("PLAY", gold))
        case .discard: line(a, label: ("DISCARD", gold))
        case .none: line(a, label: nil)
        }
        for o in a.others {
            runs.append(("\n", .white))
            line(o, label: ("or", grey))
        }
        return runs
    }

    func showMessage(_ text: String, placement p: Placement? = nil) {
        stopDots()
        if let p { placement = p }
        show([(text, NSColor(calibratedRed: 1, green: 0.55, blue: 0.5, alpha: 1))], sizingText: nil)
    }

    func hide() {
        stopDots()
        orderOut(nil)
    }

    private func stopDots() {
        dotsTimer?.invalidate()
        dotsTimer = nil
    }

    static func suitColor(_ s: Suit) -> NSColor {
        // The game's suit colours, lightened so spades and clubs read on a dark panel.
        switch s {
        case .spades: return NSColor(calibratedRed: 0.62, green: 0.60, blue: 1.00, alpha: 1)
        case .hearts: return NSColor(calibratedRed: 0.98, green: 0.36, blue: 0.50, alpha: 1)
        case .clubs: return NSColor(calibratedRed: 0.40, green: 0.85, blue: 0.70, alpha: 1)
        case .diamonds: return NSColor(calibratedRed: 1.00, green: 0.56, blue: 0.33, alpha: 1)
        }
    }

    func font(_ size: CGFloat) -> NSFont {
        if let n = fontName, let f = NSFont(name: n, size: size) { return f }
        return NSFont.monospacedSystemFont(ofSize: size * 0.8, weight: .bold)
    }

    private func show(_ runs: [(String, NSColor)], sizingText: String?) {
        guard let p = placement else { return }
        let l = OverlayLayout(runs: runs, sizingText: sizingText, anchor: p.anchor, font: font)
        label.layout = l
        label.needsDisplay = true
        // Convert from top-left global coordinates to AppKit's bottom-left ones.
        let primaryH = NSScreen.screens.first?.frame.height ?? 0
        var r = NSRect(x: l.frame.minX, y: primaryH - l.frame.maxY, width: l.frame.width, height: l.frame.height)
        // Never let the panel run off the screen it is on.
        if let screen = NSScreen.screens.first(where: { $0.frame.intersects(r) }) ?? NSScreen.main {
            let v = screen.frame
            r.origin.x = min(max(r.minX, v.minX + 8), v.maxX - r.width - 8)
            r.origin.y = min(max(r.minY, v.minY + 8), v.maxY - r.height - 8)
        }
        setFrame(r, display: true)
        orderFrontRegardless()
    }
}

/// Text, panel size and position for given text runs, relative to the counter's box.
/// Works in any unit (screen points or screenshot pixels), with y growing downwards.
struct OverlayLayout {
    var text = NSAttributedString()
    var padding = CGSize.zero
    var radius: CGFloat = 6
    var frame = CGRect.zero

    init() {}

    init(runs: [(String, NSColor)], sizingText: String?, anchor: CGRect, font: (CGFloat) -> NSFont) {
        // Size the font so its digits are as tall as the counter's.
        let size = max(8, anchor.height * 0.62 / (font(100).capHeight / 100))
        let f = font(size)
        let shadow = NSShadow()
        shadow.shadowColor = NSColor(calibratedWhite: 0, alpha: 0.55)
        shadow.shadowOffset = NSSize(width: 0, height: -size * 0.1)
        shadow.shadowBlurRadius = 0
        let t = NSMutableAttributedString()
        for (s, c) in runs {
            t.append(NSAttributedString(string: s, attributes: [.font: f, .foregroundColor: c, .shadow: shadow]))
        }
        // Several lines with tab-separated columns: a left tab stop after each column's widest cell.
        if t.string.contains("\t") {
            var widths: [CGFloat] = []
            var lineStart = 0
            for lineStr in t.string.components(separatedBy: "\n") {
                var colStart = lineStart
                for (ci, cell) in lineStr.components(separatedBy: "\t").enumerated() {
                    let w = t.attributedSubstring(from: NSRange(location: colStart, length: (cell as NSString).length)).size().width
                    if ci >= widths.count { widths.append(w) } else { widths[ci] = max(widths[ci], w) }
                    colStart += (cell as NSString).length + 1
                }
                lineStart += (lineStr as NSString).length + 1
            }
            let gap = size * 0.8
            let ps = NSMutableParagraphStyle()
            var x: CGFloat = 0
            ps.tabStops = widths.dropLast().map { w in x += w + gap; return NSTextTab(textAlignment: .left, location: x) }
            ps.lineSpacing = size * 0.15
            t.addAttribute(.paragraphStyle, value: ps, range: NSRange(location: 0, length: t.length))
        }
        let measure = sizingText.map { NSAttributedString(string: $0, attributes: [.font: f]) } ?? t
        let pad = CGSize(width: size * 0.55, height: size * 0.3)
        let ts = measure.size()
        let w = ceil(ts.width + 2 * pad.width), h = ceil(ts.height + 2 * pad.height)
        text = t
        padding = pad
        radius = size * 0.35
        // Right edge on the counter's right edge, top a little under the counter.
        frame = CGRect(x: anchor.maxX - w, y: anchor.maxY + anchor.height * 0.6, width: w, height: h)
    }

    /// Draws the panel into the current graphics context, in a box of `frame.size` at the origin.
    func draw() {
        let bounds = CGRect(origin: .zero, size: frame.size)
        let panel = NSBezierPath(roundedRect: bounds, xRadius: radius, yRadius: radius)
        NSColor(calibratedRed: 0.12, green: 0.17, blue: 0.18, alpha: 0.88).setFill()
        panel.fill()
        text.draw(at: NSPoint(x: padding.width, y: padding.height))
    }
}

private final class OverlayView: NSView {
    var layout = OverlayLayout()

    override func draw(_ dirtyRect: NSRect) {
        NSColor.clear.set()
        bounds.fill()
        layout.draw()
    }
}
