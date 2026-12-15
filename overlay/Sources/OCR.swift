import CoreGraphics
import Foundation
import Vision

/// A piece of recognised text with its box in image pixels (origin top-left).
struct TextBox: CustomStringConvertible {
    let text: String
    let rect: CGRect
    let confidence: Float

    var midX: Double { rect.midX }
    var midY: Double { rect.midY }
    var description: String {
        String(format: "%@ @(%.0f,%.0f %.0fx%.0f)", text, rect.minX, rect.minY, rect.width, rect.height)
    }

    /// "8/8" -> (8, 8); nil for anything else.
    var fraction: (Int, Int)? {
        let parts = text.replacingOccurrences(of: " ", with: "").split(separator: "/")
        guard parts.count == 2, let a = Int(parts[0]), let b = Int(parts[1]) else { return nil }
        return (a, b)
    }
}

enum OCR {
    /// Vision loads its text model on the first request (~0.25 s); doing that at launch keeps it
    /// out of the first scan.
    static func warmUp() {
        let ctx = CGContext(data: nil, width: 64, height: 32, bitsPerComponent: 8, bytesPerRow: 0,
                            space: CGColorSpaceCreateDeviceGray(), bitmapInfo: CGImageAlphaInfo.none.rawValue)!
        ctx.setFillColor(gray: 1, alpha: 1)
        ctx.fill(CGRect(x: 0, y: 0, width: 64, height: 32))
        if let img = ctx.makeImage() { _ = recognize(img) }
    }

    static func recognize(_ image: CGImage) -> [TextBox] {
        let req = VNRecognizeTextRequest()
        req.recognitionLevel = .accurate
        req.usesLanguageCorrection = false
        req.recognitionLanguages = ["en-US"]
        do { try VNImageRequestHandler(cgImage: image).perform([req]) } catch { return [] }
        let w = Double(image.width), h = Double(image.height)
        return (req.results ?? []).compactMap { obs in
            guard let c = obs.topCandidates(1).first else { return nil }
            let b = obs.boundingBox
            let r = CGRect(x: b.minX * w, y: (1 - b.maxY) * h, width: b.width * w, height: b.height * h)
            return TextBox(text: c.string.trimmingCharacters(in: .whitespaces), rect: r, confidence: c.confidence)
        }
    }
}
