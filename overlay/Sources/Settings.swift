import Foundation

/// What the user can change in the Settings window. Stored in UserDefaults; command-line flags override a value for
/// one launch, and any change made in the window is saved and applied at once.
struct Settings: Equatable {
    var scanKey = "ctrl+opt+s"
    var hideKey = "ctrl+opt+q"
    var quitKey = "ctrl+opt+shift+q"
    var recordKey = "ctrl+opt+r"     // toggles whether screen recordings (OBS) see the overlay
    var options = 3                  // discards listed, best first (1-3)
    var budget = 5.0                 // seconds: cap for the approximate solves (2-4 discards left)

    static let optionsRange = 1...3
    static let budgetRange = 1.0...20.0

    static func load() -> Settings {
        let d = UserDefaults.standard
        var s = Settings()
        s.scanKey = d.string(forKey: "scanKey") ?? s.scanKey
        s.hideKey = d.string(forKey: "hideKey") ?? s.hideKey
        s.quitKey = d.string(forKey: "quitKey") ?? s.quitKey
        s.recordKey = d.string(forKey: "recordKey") ?? s.recordKey
        if d.object(forKey: "options") != nil { s.options = d.integer(forKey: "options") }
        if d.object(forKey: "budget") != nil { s.budget = d.double(forKey: "budget") }
        s.options = min(max(s.options, optionsRange.lowerBound), optionsRange.upperBound)
        s.budget = min(max(s.budget, budgetRange.lowerBound), budgetRange.upperBound)
        return s
    }

    func save() {
        let d = UserDefaults.standard
        d.set(scanKey, forKey: "scanKey")
        d.set(hideKey, forKey: "hideKey")
        d.set(quitKey, forKey: "quitKey")
        d.set(recordKey, forKey: "recordKey")
        d.set(options, forKey: "options")
        d.set(budget, forKey: "budget")
    }

    /// The hotkeys with their names, in the order the window lists them.
    var keys: [(name: String, value: String)] {
        [("Scan", scanKey), ("Hide overlay", hideKey), ("Show in recordings", recordKey), ("Quit", quitKey)]
    }
}
