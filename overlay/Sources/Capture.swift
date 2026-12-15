import AppKit
import ScreenCaptureKit

/// A screenshot plus where it sits on screen.
struct Shot {
    let image: CGImage
    /// Captured area in global screen points, origin top-left of the main display (CoreGraphics convention).
    let frame: CGRect
}

enum CaptureError: LocalizedError {
    case noDisplay
    var errorDescription: String? { "No display to capture" }
}

enum Capture {
    /// Captures the Balatro window if it is on screen, otherwise the display under the mouse.
    /// The overlay itself is never in the picture.
    static func game() async throws -> Shot {
        let content = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
        let me = ProcessInfo.processInfo.processIdentifier
        let gameWindows = content.windows.filter { w in
            guard let app = w.owningApplication, app.processID != me, w.windowLayer == 0,
                  w.frame.width > 400, w.frame.height > 300 else { return false }
            let name = app.applicationName.lowercased()
            return name.contains("balatro") && !name.contains("launcher")
        }
        if let win = gameWindows.max(by: { $0.frame.width * $0.frame.height < $1.frame.width * $1.frame.height }) {
            let filter = SCContentFilter(desktopIndependentWindow: win)
            return Shot(image: try await grab(filter, size: win.frame.size), frame: win.frame)
        }
        let mouse = NSEvent.mouseLocation
        let screen = NSScreen.screens.first { NSMouseInRect(mouse, $0.frame, false) } ?? NSScreen.main
        let id = screen?.deviceDescription[NSDeviceDescriptionKey("NSScreenNumber")] as? CGDirectDisplayID
        guard let display = content.displays.first(where: { $0.displayID == id }) ?? content.displays.first else {
            throw CaptureError.noDisplay
        }
        let mine = content.applications.filter { $0.processID == me }
        let filter = SCContentFilter(display: display, excludingApplications: mine, exceptingWindows: [])
        return Shot(image: try await grab(filter, size: display.frame.size), frame: display.frame)
    }

    private static func grab(_ filter: SCContentFilter, size: CGSize) async throws -> CGImage {
        let cfg = SCStreamConfiguration()
        let scale = CGFloat(filter.pointPixelScale)
        cfg.width = Int(size.width * scale)
        cfg.height = Int(size.height * scale)
        cfg.showsCursor = false
        cfg.ignoreShadowsSingleWindow = true
        return try await SCScreenshotManager.captureImage(contentFilter: filter, configuration: cfg)
    }
}
