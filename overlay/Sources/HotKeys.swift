import Carbon
import Foundation

/// System-wide hotkeys via Carbon's RegisterEventHotKey (works over full-screen apps,
/// needs no Accessibility permission).
final class HotKeys {
    private static var handlers: [UInt32: () -> Void] = [:]
    private static var installed = false
    private static var refs: [EventHotKeyRef] = []

    struct Combo: CustomStringConvertible {
        let keyCode: UInt32
        let modifiers: UInt32
        let text: String
        var description: String { text }
    }

    /// Parses "ctrl+opt+s", "cmd+shift+f8", "f9" and the like.
    static func parse(_ s: String) -> Combo? {
        var mods: UInt32 = 0
        var key: UInt32?
        for part in s.lowercased().split(separator: "+").map(String.init) {
            switch part {
            case "ctrl", "control": mods |= UInt32(controlKey)
            case "opt", "option", "alt": mods |= UInt32(optionKey)
            case "cmd", "command": mods |= UInt32(cmdKey)
            case "shift": mods |= UInt32(shiftKey)
            default: key = keyCodes[part]
            }
        }
        guard let k = key else { return nil }
        return Combo(keyCode: k, modifiers: mods, text: s)
    }

    static func register(_ combo: Combo, _ handler: @escaping () -> Void) -> Bool {
        installIfNeeded()
        let id = UInt32(handlers.count + 1)
        handlers[id] = handler
        var ref: EventHotKeyRef?
        let hkID = EventHotKeyID(signature: OSType(0x424F_5659), id: id)  // 'BOVY'
        let status = RegisterEventHotKey(combo.keyCode, combo.modifiers, hkID, GetApplicationEventTarget(), 0, &ref)
        if let r = ref { refs.append(r) }
        return status == noErr
    }

    /// Removes every registered hotkey (before registering a changed set).
    static func unregisterAll() {
        for r in refs { UnregisterEventHotKey(r) }
        refs = []
        handlers = [:]
    }

    /// The key's name in `parse` syntax ("s", "f8", "space"), or nil for keys hotkeys don't support.
    static func name(forKeyCode code: UInt32) -> String? {
        keyCodes.filter { $0.value == code }.map(\.key).min { $0.count < $1.count }   // "esc" over "escape"
    }

    /// "ctrl+opt+shift+q" -> "⌃⌥⇧Q".
    static func symbols(_ s: String) -> String {
        let parts = s.lowercased().split(separator: "+").map(String.init)
        let mods: [(String, [String])] = [("⌃", ["ctrl", "control"]), ("⌥", ["opt", "option", "alt"]),
                                          ("⇧", ["shift"]), ("⌘", ["cmd", "command"])]
        let prefix = mods.filter { m in parts.contains { m.1.contains($0) } }.map(\.0).joined()
        let key = parts.last { p in !mods.contains { $0.1.contains(p) } } ?? ""
        return prefix + key.uppercased()
    }

    private static func installIfNeeded() {
        guard !installed else { return }
        installed = true
        var spec = EventTypeSpec(eventClass: OSType(kEventClassKeyboard), eventKind: UInt32(kEventHotKeyPressed))
        InstallEventHandler(GetApplicationEventTarget(), { _, event, _ in
            var hk = EventHotKeyID()
            GetEventParameter(event, EventParamName(kEventParamDirectObject), EventParamType(typeEventHotKeyID),
                              nil, MemoryLayout<EventHotKeyID>.size, nil, &hk)
            HotKeys.handlers[hk.id]?()
            return noErr
        }, 1, &spec, nil, nil)
    }

    private static let keyCodes: [String: UInt32] = {
        var m: [String: UInt32] = [
            "a": 0, "s": 1, "d": 2, "f": 3, "h": 4, "g": 5, "z": 6, "x": 7, "c": 8, "v": 9, "b": 11, "q": 12,
            "w": 13, "e": 14, "r": 15, "y": 16, "t": 17, "1": 18, "2": 19, "3": 20, "4": 21, "6": 22, "5": 23,
            "9": 25, "7": 26, "8": 28, "0": 29, "o": 31, "u": 32, "i": 34, "p": 35, "l": 37, "j": 38, "k": 40,
            "n": 45, "m": 46, "space": 49, "`": 50, "escape": 53, "esc": 53, "return": 36, "tab": 48,
        ]
        let f: [UInt32] = [122, 120, 99, 118, 96, 97, 98, 100, 101, 109, 103, 111, 105, 107, 113, 106, 64, 79, 80, 90]
        for (i, code) in f.enumerated() { m["f\(i + 1)"] = code }
        return m
    }()
}
