import AppKit
import SwiftUI

/// The Settings window: hotkeys, number of discards shown, time cap of the approximate solves, and whether screen
/// recordings see the overlay. A normal window, separate from the click-through overlay panel; every change applies
/// at once (through `onChange`) and is saved.
@MainActor
final class SettingsWindowController: NSObject, NSWindowDelegate {
    private let model: SettingsModel
    private let window: NSWindow
    private var monitor: Any?

    init(settings: Settings, onChange: @escaping (Settings) -> Void, onRecordingKey: @escaping (Bool) -> Void,
         onVisibleInRecordings: @escaping (Bool) -> Void) {
        model = SettingsModel(settings: settings, onChange: onChange, onListening: onRecordingKey,
                              onVisibleInRecordings: onVisibleInRecordings)
        window = NSWindow(contentViewController: NSHostingController(rootView: SettingsView(model: model)))
        window.title = "BalatroOverlay Settings"
        window.styleMask = [.titled, .closable]
        window.isReleasedWhenClosed = false
        super.init()
        window.delegate = self
        window.center()
        // A key field that is listening takes the next key press (with its modifiers) instead of the window.
        monitor = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self, self.model.listening != nil else { return event }
            self.model.keyPressed(code: UInt32(event.keyCode), flags: event.modifierFlags)
            return nil
        }
    }

    func show() {
        NSApp.activate()
        window.makeKeyAndOrderFront(nil)
    }

    /// The recordings toggle changed elsewhere (hotkey or Dock menu): show it without calling back.
    func setVisibleInRecordings(_ on: Bool) { model.showVisibleInRecordings(on) }

    func windowWillClose(_ notification: Notification) { model.stopListening() }
}

@MainActor
final class SettingsModel: ObservableObject {
    @Published var settings: Settings {
        didSet { if settings != oldValue { onChange(settings) } }
    }
    @Published var visibleInRecordings = OverlayWindow.visibleInRecordings {
        didSet { if !quiet && visibleInRecordings != oldValue { onVisibleInRecordings(visibleInRecordings) } }
    }
    /// The key field waiting for a key press, if any.
    @Published private(set) var listening: WritableKeyPath<Settings, String>?
    @Published private(set) var keyError: String?

    private let onChange: (Settings) -> Void
    private let onListening: (Bool) -> Void
    private let onVisibleInRecordings: (Bool) -> Void
    private var quiet = false

    init(settings: Settings, onChange: @escaping (Settings) -> Void, onListening: @escaping (Bool) -> Void,
         onVisibleInRecordings: @escaping (Bool) -> Void) {
        self.settings = settings
        self.onChange = onChange
        self.onListening = onListening
        self.onVisibleInRecordings = onVisibleInRecordings
    }

    func listen(to field: WritableKeyPath<Settings, String>) {
        if listening == nil { onListening(true) }
        listening = field
        keyError = nil
    }

    func stopListening() {
        keyError = nil
        guard listening != nil else { return }
        listening = nil
        onListening(false)
    }

    func showVisibleInRecordings(_ on: Bool) {
        quiet = true
        visibleInRecordings = on
        quiet = false
    }

    /// A key press while a field listens: Escape alone cancels; otherwise it must be a supported key with at least
    /// one modifier (F-keys may stand alone), and not already used by another action.
    func keyPressed(code: UInt32, flags: NSEvent.ModifierFlags) {
        guard let field = listening else { return }
        guard let key = HotKeys.name(forKeyCode: code) else { keyError = "That key can't be a hotkey."; return }
        var parts: [String] = []
        if flags.contains(.control) { parts.append("ctrl") }
        if flags.contains(.option) { parts.append("opt") }
        if flags.contains(.shift) { parts.append("shift") }
        if flags.contains(.command) { parts.append("cmd") }
        if parts.isEmpty && (key == "esc" || key == "escape") { stopListening(); return }
        if parts.isEmpty && !(key.hasPrefix("f") && key.count > 1) {
            keyError = "Add ctrl, opt, shift or cmd (only F-keys work alone)."
            return
        }
        let combo = (parts + [key]).joined(separator: "+")
        let fields: [(String, WritableKeyPath<Settings, String>)] =
            [("Scan", \.scanKey), ("Hide overlay", \.hideKey), ("Show in recordings", \.recordKey), ("Quit", \.quitKey)]
        if let other = fields.first(where: { $0.1 != field && settings[keyPath: $0.1] == combo }) {
            keyError = "\(HotKeys.symbols(combo)) is already used by \(other.0)."
            return
        }
        settings[keyPath: field] = combo
        stopListening()
    }
}

struct SettingsView: View {
    @ObservedObject var model: SettingsModel

    var body: some View {
        Form {
            Section("Hotkeys") {
                keyRow("Scan and advise", \.scanKey)
                keyRow("Hide overlay", \.hideKey)
                keyRow("Show in screen recordings", \.recordKey)
                keyRow("Quit", \.quitKey)
                if let e = model.keyError {
                    Text(e).foregroundStyle(.red).font(.callout)
                }
            }
            Section("Advice") {
                VStack(alignment: .leading, spacing: 4) {
                    Picker("Discard options to list", selection: $model.settings.options) {
                        ForEach(Array(Settings.optionsRange), id: \.self) { Text("\($0)").tag($0) }
                    }
                    .pickerStyle(.segmented)
                    Text("When the advice is to discard, how many different discards the overlay lists for you to pick from, best first, each with its win chance. With 1 you see only the best, and its ± is smallest.")
                        .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }
                VStack(alignment: .leading, spacing: 4) {
                    HStack {
                        Text("Time limit")
                        Slider(value: $model.settings.budget, in: Settings.budgetRange, step: 0.5)
                        Text(String(format: "%.1f s", model.settings.budget)).monospacedDigit().frame(width: 50, alignment: .trailing)
                    }
                    Text("A cap for 2–4 discards left: most solves stop on their own well before it (with 1 discard left the answer is exact and instant). More time gives a slightly better pick and a smaller ±.")
                        .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }
            }
            Section("Screen recording") {
                Toggle("Overlay visible to OBS and other recorders", isOn: $model.visibleInRecordings)
                Text("Use a Display Capture source in OBS. The overlay never appears in its own screenshots of the game.")
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            HStack {
                Spacer()
                Button("Restore defaults") { model.settings = Settings() }
            }
        }
        .formStyle(.grouped)
        .frame(width: 460, height: 690)   // a grouped Form scrolls, so it has no natural height
    }

    private func keyRow(_ title: String, _ field: WritableKeyPath<Settings, String>) -> some View {
        HStack {
            Text(title)
            Spacer()
            Button(model.listening == field ? "Press keys…  (esc cancels)" : HotKeys.symbols(model.settings[keyPath: field])) {
                model.listen(to: field)
            }
            .frame(minWidth: 170)
        }
    }
}
