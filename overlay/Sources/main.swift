import AppKit

// BalatroOverlay
//   BalatroOverlay [--scan-key ctrl+opt+s] [--hide-key ctrl+opt+q] [--quit-key ctrl+opt+shift+q] [--record-key ctrl+opt+r]
//   (keys, --budget and --options override the Settings window's saved values for this launch)
//                  [--budget 5] [--options 3] [--solver-dir <repo>] [--random] [--game-dir <Balatro.love dir>] [--no-dock]
//   BalatroOverlay parse <screenshot.png>               prints what the parser reads and the advice, as JSON
//   BalatroOverlay preview <screenshot.png> <out.png>   same, plus the overlay drawn onto the screenshot

struct Options {
    var settings = Settings.load()   // hotkeys, budget, options: saved values, then the flags below
    var solverDir: String?
    var random = false
    var gameDir = GameAssets.defaultGameDir
    var parsePath: String?
    var previewOut: String?
    var checkDir: String?
    var dock = true

    init(_ args: [String]) {
        var i = 1
        while i < args.count {
            let a = args[i]
            let next = i + 1 < args.count ? args[i + 1] : ""
            switch a {
            case "--scan-key": settings.scanKey = next; i += 1
            case "--hide-key": settings.hideKey = next; i += 1
            case "--quit-key": settings.quitKey = next; i += 1
            case "--record-key": settings.recordKey = next; i += 1
            case "--budget": settings.budget = Double(next) ?? settings.budget; i += 1
            case "--options":
                let r = Settings.optionsRange
                settings.options = max(r.lowerBound, min(r.upperBound, Int(next) ?? settings.options)); i += 1
            case "--solver-dir": solverDir = NSString(string: next).expandingTildeInPath; i += 1
            case "--random": random = true      // placeholder solver: random cards and percentage
            case "--no-dock": dock = false      // no Dock icon (then only the hotkeys control the app)
            case "--game-dir": gameDir = NSString(string: next).expandingTildeInPath; i += 1
            case "parse": parsePath = next; i += 1
            case "check": checkDir = next; i += 1   // check <dir>: case_*.png against case_*.json (overlay/testing)
            case "preview":   // preview <screenshot.png> <out.png>: draws the overlay onto the screenshot
                parsePath = next; previewOut = i + 2 < args.count ? args[i + 2] : "preview.png"; i += 2
            default: break
            }
            i += 1
        }
    }
}

let supportDir = NSString(string: "~/Library/Application Support/BalatroOverlay").expandingTildeInPath

func makeSolver(_ opts: Options) -> Solver {
    if opts.random { return RandomSolver() }
    let bundle = URL(fileURLWithPath: CommandLine.arguments[0]).resolvingSymlinksInPath()
        .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()   // .app
    guard let dir = opts.solverDir ?? V2Solver.findRepo(near: bundle) else {
        print("v2 solver not found (pass --solver-dir <repo>)")
        return UnavailableSolver(note: "Solver not found: pass --solver-dir <repo>")
    }
    return V2Solver(dir: dir, budget: opts.settings.budget, topN: opts.settings.options)
}

func describe(_ a: Advice, _ hand: [Card]) -> String {
    let verb = a.action == .play ? "play " : a.action == .discard ? "discard " : ""
    var out = verb + a.cards.map { hand[$0].code }.joined(separator: " ")
    if let p = a.probability { out += String(format: " %.2f%%", p * 100) }
    if let se = a.stdError { out += String(format: " ±%.2f", se * 100) }
    if let n = a.note { out += " (\(n))" }
    for o in a.others { out += " | or " + describe(o, hand) }
    return out
}

func stateJSON(_ r: ParseResult, advice: Advice? = nil) -> String {
    struct Out: Encodable { let state: GameState; let advice: String?; let debug: [String] }
    let enc = JSONEncoder()
    enc.outputFormatting = [.prettyPrinted, .sortedKeys]
    let out = Out(state: r.state, advice: advice.map { describe($0, r.state.hand) }, debug: r.debug)
    return String(data: (try? enc.encode(out)) ?? Data(), encoding: .utf8) ?? "{}"
}

@MainActor
final class AppDelegate: NSObject, NSApplicationDelegate {
    let opts: Options
    private(set) var settings: Settings
    private var settingsWindow: SettingsWindowController?
    let overlay = OverlayWindow()
    var parser: Parser!
    let solver: Solver
    var generation = 0
    /// The last scan whose draw pile was known, and the advice given for it (see Carry).
    var lastKnown: (state: GameState, advice: Advice?)?
    let work = DispatchQueue(label: "balatro-overlay.parse", qos: .userInitiated)

    init(opts: Options) {
        self.opts = opts
        settings = opts.settings
        solver = makeSolver(opts)
    }

    func applicationDidFinishLaunching(_ note: Notification) {
        guard let assets = GameAssets(gameDir: opts.gameDir) else {
            fail("Balatro's files were not found in \(opts.gameDir). Pass --game-dir <path to Balatro.love>.")
            return
        }
        overlay.fontName = assets.registerFont()
        parser = Parser(assets: assets)
        work.async { OCR.warmUp() }

        NSApp.mainMenu = makeMainMenu()
        if let bad = registerHotKeys() { fail(bad); return }
        print("BalatroOverlay running. Scan: \(settings.scanKey)  Hide: \(settings.hideKey)  Quit: \(settings.quitKey)"
              + "  Show in recordings: \(settings.recordKey) (now \(OverlayWindow.visibleInRecordings ? "on" : "off"))")

        // Ask for Screen Recording now rather than on the first key press.
        Task { _ = try? await Capture.game() }
    }

    /// (Re)registers the four hotkeys from `settings`. Returns an error message if a key can't be understood.
    @discardableResult
    func registerHotKeys() -> String? {
        HotKeys.unregisterAll()
        let s = settings
        guard let scan = HotKeys.parse(s.scanKey), let hide = HotKeys.parse(s.hideKey),
              let quit = HotKeys.parse(s.quitKey), let record = HotKeys.parse(s.recordKey) else {
            return "Couldn't understand the keys \(s.scanKey) / \(s.hideKey) / \(s.quitKey) / \(s.recordKey)."
        }
        let ok = [HotKeys.register(scan) { [weak self] in self?.scan() },
                  HotKeys.register(hide) { [weak self] in self?.hideOverlay() },
                  HotKeys.register(quit) { NSApp.terminate(nil) },
                  HotKeys.register(record) { [weak self] in self?.toggleRecording() }]
        if ok.contains(false) { print("warning: a hotkey is already taken by another app") }
        return nil
    }

    /// Settings window changes: save, re-register the hotkeys, pass budget and options to the solver.
    func apply(_ s: Settings) {
        guard s != settings else { return }
        let keysChanged = s.keys.map(\.value) != settings.keys.map(\.value)
        settings = s
        s.save()
        if keysChanged { registerHotKeys() }
        solver.configure(budget: s.budget, topN: s.options)
    }

    @objc func showSettings() {
        if settingsWindow == nil {
            settingsWindow = SettingsWindowController(
                settings: settings,
                onChange: { [weak self] in self?.apply($0) },
                onRecordingKey: { [weak self] recording in
                    // while a key field listens, the old hotkeys must not fire (or swallow the keys)
                    if recording { HotKeys.unregisterAll() } else { self?.registerHotKeys() }
                },
                onVisibleInRecordings: { [weak self] in self?.overlay.setVisibleInRecordings($0) })
        }
        settingsWindow?.show()
    }

    // Clicking the Dock icon (or opening the app again) while it runs opens Settings.
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool {
        showSettings()
        return false
    }

    private func makeMainMenu() -> NSMenu {
        let main = NSMenu(), appItem = NSMenuItem()
        main.addItem(appItem)
        let app = NSMenu()
        app.addItem(withTitle: "Settings…", action: #selector(showSettings), keyEquivalent: ",").target = self
        app.addItem(.separator())
        app.addItem(withTitle: "Quit BalatroOverlay", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        appItem.submenu = app
        let editItem = NSMenuItem()   // copy/paste in text fields
        main.addItem(editItem)
        let edit = NSMenu(title: "Edit")
        edit.addItem(withTitle: "Cut", action: #selector(NSText.cut(_:)), keyEquivalent: "x")
        edit.addItem(withTitle: "Copy", action: #selector(NSText.copy(_:)), keyEquivalent: "c")
        edit.addItem(withTitle: "Paste", action: #selector(NSText.paste(_:)), keyEquivalent: "v")
        edit.addItem(withTitle: "Select All", action: #selector(NSText.selectAll(_:)), keyEquivalent: "a")
        editItem.submenu = edit
        return main
    }

    private func fail(_ msg: String) {
        print(msg)
        let alert = NSAlert()
        alert.messageText = "BalatroOverlay"
        alert.informativeText = msg
        alert.runModal()
        NSApp.terminate(nil)
    }

    @objc private func menuScan() { scan() }
    @objc private func menuHide() { hideOverlay() }
    @objc private func menuRecording() { toggleRecording() }

    func toggleRecording() {
        let on = !OverlayWindow.visibleInRecordings
        overlay.setVisibleInRecordings(on)
        settingsWindow?.setVisibleInRecordings(on)
        print("overlay visible in screen recordings: \(on ? "on" : "off")")
    }

    // Right-click menu on the Dock icon (Quit is added by macOS).
    func applicationDockMenu(_ sender: NSApplication) -> NSMenu? {
        let menu = NSMenu()
        menu.addItem(withTitle: "Scan now (\(settings.scanKey))", action: #selector(menuScan), keyEquivalent: "").target = self
        menu.addItem(withTitle: "Hide overlay (\(settings.hideKey))", action: #selector(menuHide), keyEquivalent: "").target = self
        let rec = menu.addItem(withTitle: "Show in screen recordings (\(settings.recordKey))", action: #selector(menuRecording), keyEquivalent: "")
        rec.target = self
        rec.state = OverlayWindow.visibleInRecordings ? .on : .off
        menu.addItem(withTitle: "Show last capture", action: #selector(menuReveal), keyEquivalent: "").target = self
        menu.addItem(withTitle: "Settings…", action: #selector(showSettings), keyEquivalent: "").target = self
        return menu
    }
    @objc private func menuReveal() {
        NSWorkspace.shared.selectFile(supportDir + "/last.png", inFileViewerRootedAtPath: supportDir)
    }

    /// The main display in global top-left points (the same convention as screenshots).
    static func mainDisplayFrame() -> CGRect {
        let f = NSScreen.main?.frame ?? CGRect(x: 0, y: 0, width: 1512, height: 982)
        let primaryH = NSScreen.screens.first?.frame.height ?? f.height
        return CGRect(x: f.minX, y: primaryH - f.maxY, width: f.width, height: f.height)
    }

    func hideOverlay() {
        generation += 1   // drop any scan still in flight
        solver.cancel()
        overlay.hide()
    }

    func applicationWillTerminate(_ note: Notification) { solver.cancel() }

    func scan() {
        generation += 1
        solver.cancel()
        let gen = generation
        if overlay.hasPlacement { overlay.showThinking() }
        Task { @MainActor in
            let shot: Shot
            let tCap = Date()
            do { shot = try await Capture.game() } catch {
                guard gen == self.generation else { return }
                print("capture failed: \(error)")
                self.overlay.showMessage("No screen access: see BalatroOverlay in Screen Recording settings",
                                         placement: self.overlay.hasPlacement ? nil : Placement.guess(frame: Self.mainDisplayFrame()))
                return
            }
            guard gen == self.generation else { return }
            if !self.overlay.hasPlacement { self.overlay.showThinking(Placement.guess(for: shot)) }
            let capture = Date().timeIntervalSince(tCap)
            let parser = self.parser!, solver = self.solver, prev = self.lastKnown
            self.work.async {
                let img = RGBAImage(cgImage: shot.image)
                let t0 = Date()
                var res = parser.parse(img)
                if Carry.apply(prev: prev?.state, advice: prev?.advice, to: &res.state) {
                    res.state.warnings.removeAll { $0.hasPrefix("remaining cards unknown") }
                }
                let tParse = Date().timeIntervalSince(t0)
                let advice = res.state.hand.isEmpty ? nil : solver.advise(res.state)
                let dt = Date().timeIntervalSince(t0)
                Task { @MainActor in
                    guard gen == self.generation else { return }
                    if res.state.remaining != nil { self.lastKnown = (res.state, advice) }
                    let place = res.consumableAnchor.map { Placement(pixelRect: $0, shot: shot) }
                    if let a = advice {
                        self.overlay.showRuns(OverlayWindow.runs(for: a, hand: res.state.hand), placement: place)
                    } else {
                        self.overlay.showMessage("Couldn't read the hand", placement: place)
                    }
                    let s = res.state
                    print(String(format: "[capture %.2fs, read %.2fs, total %.2fs] deck=%@ discards=%@ hand=%@ remaining=%@ -> %@",
                                 capture, tParse, dt, s.deck ?? "?", s.discards.map(String.init) ?? "?",
                                 s.hand.map(\.code).joined(separator: " "),
                                 s.remainingSource.map { "\(s.remaining?.values.reduce(0, +) ?? 0) (\($0))" } ?? "?",
                                 advice.map { describe($0, s.hand) } ?? "-"))
                    for w in s.warnings { print("  warning: \(w)") }
                }
                // Keep the last capture and what was read from it, for checking misreads.
                try? FileManager.default.createDirectory(atPath: supportDir, withIntermediateDirectories: true)
                img.writePNG(supportDir + "/last.png")
                try? stateJSON(res, advice: advice).write(toFile: supportDir + "/last.json", atomically: true, encoding: .utf8)
            }
        }
    }
}

setvbuf(stdout, nil, _IOLBF, 0)
let opts = Options(CommandLine.arguments)

/// Parses every case_NNN.png in `dir` and compares it with the true state in case_NNN.json.
func runCheck(_ dir: String, gameDir: String) -> Int32 {
    guard let assets = GameAssets(gameDir: gameDir) else { print("game files not found"); return 1 }
    let parser = Parser(assets: assets)
    let files = ((try? FileManager.default.contentsOfDirectory(atPath: dir)) ?? [])
        .filter { $0.hasPrefix("case_") && $0.hasSuffix(".json") }.sorted()
    var fields: [String: (ok: Int, n: Int)] = [:]
    var perfect = 0
    for f in files {
        let base = dir + "/" + f.dropLast(5)
        guard let data = FileManager.default.contents(atPath: base + ".json"),
              let t = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let img = RGBAImage.load(path: base + ".png") else { continue }
        let s = parser.parse(img).state
        var bad: [String] = []
        func check(_ name: String, _ ok: Bool, _ msg: @autoclosure () -> String) {
            fields[name, default: (0, 0)].n += 1
            if ok { fields[name]!.ok += 1 } else { bad.append(msg()) }
        }
        let hand = t["hand"] as? [String] ?? []
        check("deck", s.deck == t["deck"] as? String, "deck \(s.deck ?? "nil") vs \(t["deck"] ?? "")")
        check("hand", s.hand.map(\.code) == hand, "hand \(s.hand.map(\.code).joined(separator: " ")) vs \(hand.joined(separator: " "))")
        check("discards", s.discards == t["discards"] as? Int, "discards \(s.discards.map(String.init) ?? "nil") vs \(t["discards"] ?? "")")
        check("hands", s.hands == t["hands"] as? Int, "hands \(s.hands.map(String.init) ?? "nil") vs \(t["hands"] ?? "")")
        check("handLimit", s.handLimit == t["handLimit"] as? Int, "handLimit \(s.handLimit.map(String.init) ?? "nil") vs \(t["handLimit"] ?? "")")
        let dc = t["deckCount"] as? [Int] ?? []
        check("deckCount", s.deckCount == dc, "deckCount \(s.deckCount ?? []) vs \(dc)")
        let truthRem = (t["remaining"] as? [String: Int]) ?? [:]
        if t["tableShown"] as? Bool == true {
            check("table", s.remainingSource == "table" && s.remaining == truthRem,
                  "table \(s.remainingSource ?? "nil"): \(s.remaining?.count ?? 0) kinds vs \(truthRem.count)")
        } else if let r = s.remaining {   // inferred: must be right when given
            check("inferred", r == truthRem, "inferred pile wrong")
        }
        if bad.isEmpty { perfect += 1 }
        print("\(f.dropLast(5)) [\(t["deck"] ?? "")\(t["highContrast"] as? Bool == true ? ", hc" : "")\(t["tableShown"] as? Bool == true ? ", table" : "")\((t["raised"] as? [String])?.isEmpty == false ? ", raised" : "")] "
              + (bad.isEmpty ? "ok" : bad.joined(separator: "; ")))
    }
    print("\n\(perfect)/\(files.count) cases fully right")
    for (k, v) in fields.sorted(by: { $0.key < $1.key }) { print("  \(k): \(v.ok)/\(v.n)") }
    return perfect == files.count ? 0 : 2
}

if let dir = opts.checkDir { exit(runCheck(dir, gameDir: opts.gameDir)) }

if let path = opts.parsePath {
    guard let assets = GameAssets(gameDir: opts.gameDir) else {
        print("Balatro's files were not found in \(opts.gameDir); pass --game-dir"); exit(1)
    }
    guard let img = RGBAImage.load(path: path) else { print("can't read \(path)"); exit(1) }
    let parser = Parser(assets: assets)
    let t0 = Date()
    let res = parser.parse(img)
    let tParse = Date().timeIntervalSince(t0)
    let advice = res.state.hand.isEmpty ? nil : makeSolver(opts).advise(res.state)
    print(stateJSON(res, advice: advice))
    if let a = res.consumableAnchor { print("consumable counter at \(a)") }
    if let out = opts.previewOut, let anchor = res.consumableAnchor, let advice {
        let w = OverlayWindow()
        w.fontName = assets.registerFont()
        let layout = OverlayLayout(runs: OverlayWindow.runs(for: advice, hand: res.state.hand),
                                   sizingText: nil, anchor: anchor, font: w.font)
        let rep = NSBitmapImageRep(cgImage: img.cgImage())
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = NSGraphicsContext(bitmapImageRep: rep)
        let t = NSAffineTransform()   // bitmap is y-up: place the panel's bottom-left corner
        t.translateX(by: layout.frame.minX, yBy: CGFloat(img.height) - layout.frame.maxY)
        t.concat()
        layout.draw()
        NSGraphicsContext.restoreGraphicsState()
        try? rep.representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: out))
        print("preview written to \(out)")
    }
    print(String(format: "read in %.2fs, total %.2fs", tParse, Date().timeIntervalSince(t0)))
    exit(0)
}

MainActor.assumeIsolated {
    let app = NSApplication.shared
    app.setActivationPolicy(opts.dock ? .regular : .accessory)
    let delegate = AppDelegate(opts: opts)
    app.delegate = delegate
    app.run()
}
