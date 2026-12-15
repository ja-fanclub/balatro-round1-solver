import CoreGraphics
import Foundation

enum Suit: Int, CaseIterable, Codable {
    // Order used by the game's "View Deck" table, top to bottom.
    case spades = 0, hearts, clubs, diamonds

    var letter: String { ["S", "H", "C", "D"][rawValue] }
    /// Row of this suit in 8BitDeck.png.
    var atlasRow: Int { [3, 0, 1, 2][rawValue] }
}

struct Card: Hashable, Codable, CustomStringConvertible {
    let rank: Int   // 2...14, ace = 14
    let suit: Suit

    static let rankNames = [2: "2", 3: "3", 4: "4", 5: "5", 6: "6", 7: "7", 8: "8", 9: "9",
                            10: "10", 11: "J", 12: "Q", 13: "K", 14: "A"]
    var code: String { Card.rankNames[rank]! + suit.letter }
    var description: String { code }

    init(rank: Int, suit: Suit) { self.rank = rank; self.suit = suit }

    // Encoded as its code ("10S", "QH") to keep the JSON readable.
    /// "10S", "QH", ...
    init?(code s: String) {
        guard let letter = s.last, let suit = Suit.allCases.first(where: { $0.letter == String(letter) }),
              let rank = Card.rankNames.first(where: { $0.value == String(s.dropLast()) })?.key else { return nil }
        self.init(rank: rank, suit: suit)
    }

    init(from decoder: Decoder) throws {
        let s = try decoder.singleValueContainer().decode(String.self)
        guard let c = Card(code: s) else {
            throw DecodingError.dataCorrupted(.init(codingPath: decoder.codingPath, debugDescription: "bad card \(s)"))
        }
        self = c
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.singleValueContainer()
        try c.encode(code)
    }
}

/// Everything read from one screenshot.
struct GameState: Codable, Sendable {
    var deck: String?
    var hand: [Card] = []                 // left to right, as on screen
    var handLimit: Int?
    var discards: Int?
    var hands: Int?
    var deckCount: [Int]?                 // "44/52" -> [44, 52]
    /// Cards still in the draw pile, as code -> count (only cards with count > 0).
    var remaining: [String: Int]?
    /// "table" (read from the View Deck popup), "inferred" (full deck minus hand) or nil.
    var remainingSource: String?
    var warnings: [String] = []
}

struct ParseResult {
    var state = GameState()
    /// Box of the consumables counter ("0/2") in image pixels, origin top-left.
    var consumableAnchor: CGRect?
    var imageSize = CGSize.zero
    var debug: [String] = []
}
