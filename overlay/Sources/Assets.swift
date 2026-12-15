import CoreText
import Foundation

/// Sprites and the font, read at runtime from the user's own Balatro install (nothing is bundled).
final class GameAssets {
    static let defaultGameDir = NSString(string:
        "~/Library/Application Support/Steam/steamapps/common/Balatro/Balatro.app/Contents/Resources/Balatro.love"
    ).expandingTildeInPath

    /// Deck backs and their cell in Enhancers.png (from game.lua, `G.P_CENTERS.b_*`).
    static let backs: [(name: String, x: Int, y: Int)] = [
        ("Red", 0, 0), ("Blue", 0, 2), ("Yellow", 1, 2), ("Green", 2, 2), ("Black", 3, 2),
        ("Magic", 0, 3), ("Nebula", 3, 0), ("Ghost", 6, 2), ("Abandoned", 3, 3), ("Checkered", 1, 3),
        ("Zodiac", 3, 4), ("Painted", 4, 3), ("Anaglyph", 2, 4), ("Plasma", 4, 2), ("Erratic", 2, 3),
        ("Challenge", 0, 4),
        ("Locked", 4, 0),   // what the game draws for a deck that isn't unlocked
    ]

    /// Sprite cell size in the 2x atlases.
    static let cellW = 142, cellH = 190

    let dir: String
    let deckAtlases: [RGBAImage]   // 8BitDeck.png and the high-contrast 8BitDeck_opt2.png
    let enhancers: RGBAImage
    let fontPath: String

    init?(gameDir: String = GameAssets.defaultGameDir) {
        dir = gameDir
        let tex = gameDir + "/resources/textures/2x/"
        guard let deck = RGBAImage.load(path: tex + "8BitDeck.png"),
              let enh = RGBAImage.load(path: tex + "Enhancers.png") else { return nil }
        var atlases = [deck]
        if let hc = RGBAImage.load(path: tex + "8BitDeck_opt2.png") { atlases.append(hc) }
        deckAtlases = atlases
        enhancers = enh
        fontPath = gameDir + "/resources/fonts/m6x11plus.ttf"
    }

    /// Enhancers cell (x, y) as its own image.
    func enhancerCell(_ x: Int, _ y: Int) -> RGBAImage {
        enhancers.crop(x: x * Self.cellW, y: y * Self.cellH, w: Self.cellW, h: Self.cellH)
    }

    /// A playing card as drawn in game: the blank card (Enhancers 1,0) with the rank/suit layer over it.
    /// `suitRow` follows the atlas: 0 hearts, 1 clubs, 2 diamonds, 3 spades; `rankCol` 0 = "2" ... 12 = ace.
    func cardImage(atlas: Int, suitRow: Int, rankCol: Int) -> RGBAImage {
        var base = enhancerCell(1, 0)
        let a = deckAtlases[atlas]
        let ox = rankCol * Self.cellW, oy = suitRow * Self.cellH
        for y in 0..<Self.cellH {
            for x in 0..<Self.cellW {
                let s = ((oy + y) * a.width + ox + x) * 4
                let alpha = Int(a.data[s + 3])
                if alpha == 0 { continue }
                let d = (y * base.width + x) * 4
                for c in 0..<3 {   // the atlas is premultiplied after loading
                    base.data[d + c] = UInt8(min(255, Int(a.data[s + c]) + Int(base.data[d + c]) * (255 - alpha) / 255))
                }
                base.data[d + 3] = 255
            }
        }
        return base
    }

    /// Registers the game's m6x11plus font for this process and returns its PostScript name.
    func registerFont() -> String? {
        let url = URL(fileURLWithPath: fontPath) as CFURL
        CTFontManagerRegisterFontsForURL(url, .process, nil)
        guard let descs = CTFontManagerCreateFontDescriptorsFromURL(url) as? [CTFontDescriptor],
              let d = descs.first,
              let name = CTFontDescriptorCopyAttribute(d, kCTFontNameAttribute) as? String else { return nil }
        return name
    }
}
