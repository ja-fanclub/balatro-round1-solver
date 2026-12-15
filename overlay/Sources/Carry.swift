import Foundation

/// Works out the draw pile from the previous scan when the View Deck table isn't on screen.
enum Carry {
    /// Fills `state.remaining` from `prev` (a scan whose pile was known) when the screenshots show that
    /// either nothing changed, or exactly one discard was made and it was the advised one. Returns
    /// whether it did.
    static func apply(prev: GameState?, advice: Advice?, to state: inout GameState) -> Bool {
        guard state.remaining == nil, let prev, let pile = prev.remaining, !state.hand.isEmpty,
              prev.deck == state.deck, prev.hands == state.hands,
              let d0 = prev.discards, let d1 = state.discards,
              let c0 = prev.deckCount, let c1 = state.deckCount, c0.count == 2, c1.count == 2, c0[1] == c1[1]
        else { return false }
        let now = codes(state.hand)

        // A rescan of the same position.
        if d1 == d0, c1[0] == c0[0], now == codes(prev.hand) {
            state.remaining = pile
            state.remainingSource = "previous scan"
            return true
        }

        // The advised discard: one discard used, every kept card still in hand, the rest freshly drawn.
        guard d1 == d0 - 1, let a = advice, a.action == .discard, !a.cards.isEmpty else { return false }
        var kept = codes(prev.hand)
        for i in a.cards where i < prev.hand.count { kept[prev.hand[i].code, default: 0] -= 1 }
        var drawn = now
        for (c, n) in kept where n > 0 {
            guard (drawn[c] ?? 0) >= n else { return false }   // a card that should have stayed is gone
            drawn[c]! -= n
        }
        drawn = drawn.filter { $0.value > 0 }
        let nDrawn = drawn.values.reduce(0, +)
        guard nDrawn == min(a.cards.count, c0[0]), c1[0] == c0[0] - nDrawn else { return false }
        var rest = pile
        for (c, n) in drawn {
            guard (rest[c] ?? 0) >= n else { return false }      // drawn card wasn't in the pile
            rest[c]! -= n
        }
        state.remaining = rest.filter { $0.value > 0 }
        state.remainingSource = "after advised discard"
        return true
    }

    private static func codes(_ cards: [Card]) -> [String: Int] {
        var m: [String: Int] = [:]
        for c in cards { m[c.code, default: 0] += 1 }
        return m
    }
}
