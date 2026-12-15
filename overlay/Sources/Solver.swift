import Foundation

/// What to do with the current hand.
struct Advice: Sendable {
    enum Action { case play, discard, none }
    var action: Action
    var cards: [Int] = []          // indices into `state.hand`, in hand order
    var probability: Double?       // P(clearing the blind) under this advice
    var stdError: Double?          // standard error of `probability` when it is a sampled estimate
    var note: String?              // shown instead of cards when nothing can be advised
    var others: [Advice] = []      // runner-up discards, best first (shown under this one)
}

protocol Solver: Sendable {
    func advise(_ state: GameState) -> Advice
    /// Stops a solve still in progress (a newer scan, hide or quit).
    func cancel()
}

/// No solver available: every scan shows `note` instead of advice.
struct UnavailableSolver: Solver {
    let note: String
    func advise(_ state: GameState) -> Advice { Advice(action: .none, note: note) }
    func cancel() {}
}

/// Placeholder (`--random`): five random hand cards and a random percentage, for testing the display.
struct RandomSolver: Solver {
    func advise(_ state: GameState) -> Advice {
        Advice(action: .none, cards: Array(Array(state.hand.indices).shuffled().prefix(5)).sorted(),
               probability: Double.random(in: 0...1))
    }
    func cancel() {}
}

/// The round-1 solver (`v2` in the repository root): with d discards left, which cards to discard
/// to maximise P(the first hand played clears the Small Blind). A hand that already wins is played.
final class V2Solver: Solver, @unchecked Sendable {
    let dir: String          // repository root: holds `v2` and `cache/*.prob`
    let budget: Double       // seconds per race solve (d >= 2)
    let topN: Int            // discards shown (best first)
    private let lock = NSLock()
    private var running: Process?
    private var probs: [String: Prob] = [:]

    /// A `.prob` file: card types and minimal winning sets ("edges") as bit masks over them.
    private struct Prob {
        var index: [Int: Int] = [:]     // rank * 4 + suit -> type index
        var edges: [UInt64] = []
    }

    init(dir: String, budget: Double, topN: Int = 3) {
        self.dir = dir
        self.budget = budget
        self.topN = topN
    }

    static func findRepo(near bundle: URL) -> String? {
        // The app is built into <repo>/overlay/BalatroOverlay.app.
        let candidates = [bundle.deletingLastPathComponent().deletingLastPathComponent().path,
                          NSString(string: "~/Developer/balatro_r1").expandingTildeInPath]
        return candidates.first { FileManager.default.isExecutableFile(atPath: $0 + "/v2") }
    }

    /// Which problem file models this deck. nil: unsupported.
    static func probName(deck: String?) -> String? {
        switch deck {
        case "Abandoned": return "Abandoned"
        case "Plasma": return "Plasma"
        case "Checkered": return "Checkered"
        case "Erratic": return nil     // random deck contents: not supported by v2
        default: return "Standard"     // every other deck is the standard 52 cards (Painted: 10-card hand)
        }
    }

    private func prob(_ name: String) -> Prob? {
        lock.lock(); defer { lock.unlock() }
        if let p = probs[name] { return p }
        guard let text = try? String(contentsOfFile: "\(dir)/cache/\(name).prob", encoding: .utf8) else { return nil }
        let nums = text.split(whereSeparator: \.isWhitespace)
        guard nums.count >= 3, let nt = Int(nums[0]), let ne = Int(nums[1]), nums.count >= 3 + 3 * nt + ne else { return nil }
        var p = Prob()
        for i in 0..<nt {
            let r = Int(nums[3 + 3 * i])!, s = Int(nums[4 + 3 * i])!
            p.index[r * 4 + s] = i
        }
        p.edges = (0..<ne).map { UInt64(nums[3 + 3 * nt + $0])! }
        probs[name] = p
        return p
    }

    func advise(_ state: GameState) -> Advice {
        guard let name = Self.probName(deck: state.deck) else {
            return Advice(action: .none, note: "\(state.deck ?? "This") deck isn't supported")
        }
        guard let p = prob(name) else { return Advice(action: .none, note: "Solver files missing in \(dir)/cache") }
        let checkered = name == "Checkered"

        // Bits for the hand, card by card. Checkered holds two copies of each spade/heart: the second
        // copy uses the club/diamond slot (cache/Checkered.prob layout).
        var H: UInt64 = 0
        var handBits: [UInt64] = []
        for c in state.hand {
            guard let bit = slot(p, c, taken: H, checkered: checkered) else {
                return Advice(action: .none, note: "\(c.code) can't be in a \(state.deck ?? "") deck: misread?")
            }
            H |= bit
            handBits.append(bit)
        }
        // Already winning: play the cards of a winning set.
        if let e = p.edges.first(where: { $0 & ~H == 0 }) {
            return Advice(action: .play, cards: handBits.indices.filter { handBits[$0] & e != 0 }, probability: 1)
        }
        guard let d = state.discards else { return Advice(action: .none, note: "Couldn't read discards") }
        guard d > 0 else { return Advice(action: .none, probability: 0, note: "No winning hand") }
        guard let rem = state.remaining else { return Advice(action: .none, note: "Hover the deck, then scan") }

        var R: UInt64 = 0
        for (code, n) in rem {
            guard let c = Card(code: code) else { continue }
            for _ in 0..<n { if let bit = slot(p, c, taken: H | R, checkered: checkered) { R |= bit } }
        }

        guard let out = runRace(name: name, d: min(d, 4), H: H, R: R) else {
            return Advice(action: .none, note: "Solver failed")
        }
        func discard(_ keep: UInt64, _ v: Double, _ se: Double?) -> Advice {
            Advice(action: .discard, cards: handBits.indices.filter { handBits[$0] & keep == 0 },
                   probability: v, stdError: d >= 2 ? se : nil)   // d = 1 is exact
        }
        guard let top = out.top, let first = top.first else { return discard(out.keep, out.value, out.se) }
        var a = discard(first.keep, first.value, first.se)
        a.others = top.dropFirst().map { discard($0.keep, $0.value, $0.se) }
        return a
    }

    private func slot(_ p: Prob, _ c: Card, taken: UInt64, checkered: Bool) -> UInt64? {
        let suit = c.suit.rawValue   // S, H, C, D = 0...3, as in the .prob files
        let suits = checkered ? (suit <= 1 ? [suit, suit + 2] : []) : [suit]
        for s in suits {
            if let i = p.index[c.rank * 4 + s], taken & (1 << UInt64(i)) == 0 { return 1 << UInt64(i) }
        }
        return nil
    }

    /// `v2 race` with the recommended ~budget-seconds settings (HANDOFF.md section 4); d = 1 is exact.
    private func runRace(name: String, d: Int, H: UInt64, R: UInt64)
        -> (value: Double, keep: UInt64, se: Double?, top: [(keep: UInt64, value: Double, se: Double)]?)? {
        let levels: [Int: [String]] = [
            1: [],
            2: ["16", "16", "4096", "0", "2"],
            3: ["3", "4", "8", "0", "1.5", "16", "8", "4096", "0", "2"],                        // light inner level (HANDOFF 13)
            4: ["3", "4", "8", "0", "1.5", "2", "4", "8", "0", "1.5", "16", "4", "4096", "0", "2"],
        ]
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: dir + "/v2")
        proc.currentDirectoryURL = URL(fileURLWithPath: dir)
        proc.arguments = ["cache/\(name).prob", "race", String(d)] + levels[d]! + ["0"]
        var env = ProcessInfo.processInfo.environment
        env["RACE_R"] = "1"
        env["COND"] = "1"
        env["THREADS"] = String(min(64, ProcessInfo.processInfo.activeProcessorCount))
        env["RACE_BUDGET"] = String(budget)
        env["RESCORE"] = "-1"
        env["RESCORE_IN"] = "4"
        env["RACE_SH"] = "1"
        env["RACE_CV"] = "1"      // control variates (HANDOFF 13)
        env["RACE_ADAPT"] = "1"   // stop once the pick is settled; the budget is only a cap
        env["RACE_TOPN"] = String(topN)   // best `topN` keeps, each re-scored with its own standard error
        proc.environment = env
        let input = Pipe(), output = Pipe()
        proc.standardInput = input
        proc.standardOutput = output
        proc.standardError = FileHandle.nullDevice
        lock.lock()
        do { try proc.run() } catch { lock.unlock(); return nil }
        running = proc
        lock.unlock()
        input.fileHandleForWriting.write("\(H) \(R)\n".data(using: .utf8)!)
        try? input.fileHandleForWriting.close()
        let data = output.fileHandleForReading.readDataToEndOfFile()
        proc.waitUntilExit()
        lock.lock(); if running === proc { running = nil }; lock.unlock()
        // "H value K seconds samples V1calls se <SE> raw <mean> nrs <n>" (se: of the re-scored value)
        // With RACE_TOPN, a second line "top K1 v1 se1 K2 v2 se2 ...", best first.
        let lines = String(decoding: data, as: UTF8.self).split(separator: "\n")
        guard proc.terminationStatus == 0, let main = lines.first else { return nil }
        let f = main.split(whereSeparator: \.isWhitespace)
        guard f.count >= 3, let v = Double(f[1]), let k = UInt64(f[2]) else { return nil }
        let se = f.firstIndex(of: "se").flatMap { $0 + 1 < f.count ? Double(f[$0 + 1]) : nil }
        var top: [(keep: UInt64, value: Double, se: Double)]?
        if let t = lines.first(where: { $0.hasPrefix("top ") }) {
            let g = t.split(whereSeparator: \.isWhitespace).dropFirst().map(String.init)
            top = stride(from: 0, to: g.count - 2, by: 3).compactMap { i in
                guard let kk = UInt64(g[i]), let vv = Double(g[i + 1]), let ss = Double(g[i + 2]) else { return nil }
                return (kk, vv, ss)
            }
        }
        return (v, k, se, top)
    }

    func cancel() {
        lock.lock(); let p = running; running = nil; lock.unlock()
        guard let p, p.isRunning else { return }
        // race forks worker processes: stop them too.
        let kill = Process()
        kill.executableURL = URL(fileURLWithPath: "/usr/bin/pkill")
        kill.arguments = ["-TERM", "-P", String(p.processIdentifier)]
        try? kill.run()
        kill.waitUntilExit()
        p.terminate()
    }
}
