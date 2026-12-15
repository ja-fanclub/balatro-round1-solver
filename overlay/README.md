# BalatroOverlay

A Dock app for macOS 14+. Press a hotkey while playing: it screenshots the game, reads the
state, shows "Thinking…" in a small click-through panel under the consumables counter ("0/2"),
runs the round-1 solver (`v2`) on it, then shows its advice and the chance of clearing the Small Blind:

- `PLAY  10S 9S 8S 7S 6S   100%`: the hand already holds a winner.
- `DISCARD  5C 4C 2H   41.3% ±0.2`: discard these (in hand order), then keep following the advice.
  The ± is the standard error of the solver's estimate (2–4 discards left); with 1 discard left the
  percentage is exact and has no ±.

"Thinking…" lasts as long as the work does: about 1 s to read the screenshot, then the solve
(instant with 1 discard left; with 2–4 it stops as soon as the pick is settled, usually 0.1–1.5 s, and `--budget`, default 5 s, is only a cap).

| Key | Action |
|---|---|
| `ctrl+opt+S` | Screenshot, read the game, show a new pick (press again for a fresh read) |
| `ctrl+opt+Q` | Hide the overlay (and stop a solve in progress); the app keeps running |
| `ctrl+opt+R` | Show / hide the overlay in screen recordings (OBS: use a Display Capture source, or a Window Capture of BalatroOverlay; a Balatro window capture never contains it) |
| `ctrl+opt+shift+Q` | Quit the app (or Quit from the Dock icon) |

Right-click the Dock icon for Scan, Hide, "Show last capture", Settings and Quit.

## Install from a release

Download `BalatroOverlay-<version>-macOS-arm64.zip` from the GitHub release (Apple Silicon, macOS 14+), unzip it and
move `BalatroOverlay.app` to Applications. The solver is inside the app; it reads card sprites and the font from your
own Balatro install (Steam). The app is signed ad hoc (no Apple Developer ID), so macOS blocks the first launch:
either run `xattr -dr com.apple.quarantine /Applications/BalatroOverlay.app` once, or open it, then System Settings →
Privacy & Security → "Open Anyway". On the first scan, allow Screen Recording when asked.

To build a release zip yourself: `release/build_mac.sh <version>` (writes `dist/`).

## Settings

Click the Dock icon (or Settings… in the app menu, cmd+,) to open the Settings window, separate from the overlay:

- **Hotkeys**: click a key, then press the new combination (at least one of ctrl/opt/shift/cmd; F-keys may stand alone;
  Esc cancels). A key already used by another action is refused.
- **Discard options to list**: 1–3, how many different discards the overlay lists when it advises a discard, best first, each with its win chance.
- **Time limit**: 1–20 s, the cap for solves with 2–4 discards left (1 discard left is exact and instant).
- **Overlay visible to OBS and other recorders**: the same switch as ctrl+opt+R.

Changes apply at once and are remembered. Command-line flags below override a saved value for that launch only.

## Build and run

```bash
overlay/build.sh
open overlay/BalatroOverlay.app
```

On first launch macOS asks for **Screen Recording** permission (System Settings → Privacy & Security →
Screen & System Audio Recording). Allow it, then quit and reopen the app.

### Stable signing (so rebuilds keep the permission)

macOS ties the permission to the app's signature. `build.sh` signs with a local self-signed certificate
named "BalatroOverlay Local Signing" when the login keychain has one, so every build has the same
signature. Without it the build is signed ad hoc and macOS asks again after each rebuild. To create the
certificate on a new Mac (it can only sign, is valid 10 years, and is not trusted for anything else):

```bash
cd "$(mktemp -d)" && umask 077
printf '[req]\ndistinguished_name=dn\nx509_extensions=ext\nprompt=no\n[dn]\nCN=BalatroOverlay Local Signing\n[ext]\nbasicConstraints=critical,CA:false\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=critical,codeSigning\n' > c.cnf
openssl req -x509 -newkey rsa:2048 -nodes -days 3650 -config c.cnf -keyout k.pem -out c.pem
openssl pkcs12 -export -inkey k.pem -in c.pem -name "BalatroOverlay Local Signing" -out i.p12 \
    -passout pass:tmp -keypbe PBE-SHA1-3DES -certpbe PBE-SHA1-3DES -macalg sha1
security import i.p12 -k ~/Library/Keychains/login.keychain-db -P tmp -T /usr/bin/codesign
rm k.pem i.p12
```

After switching from ad hoc to the certificate, clear the old permission once with
`tccutil reset ScreenCapture local.balatro-overlay`, reopen the app and allow it. To remove the
certificate: Keychain Access → My Certificates → "BalatroOverlay Local Signing" → Delete.

Options (run the binary directly to pass them):

```bash
overlay/BalatroOverlay.app/Contents/MacOS/BalatroOverlay --scan-key ctrl+opt+s --hide-key ctrl+opt+q --quit-key ctrl+opt+shift+q
```

Keys are written like `cmd+shift+f8`, `ctrl+opt+space`, `f9`. Other options:

| Option | Meaning |
|---|---|
| `--budget <s>` | Seconds per solve with 2–4 discards left (default 5). |
| `--options <n>` | Discards listed, best first (1–3, default 3). Each gets its own ±; the re-scoring time is shared between them, so each ± is about √n times wider than with `--options 1`. |
| `--solver-dir <repo>` | Where `v2` and `cache/*.prob` are (default: the repository the app was built in). |
| `--random` | Placeholder mode: 5 random hand cards and a random percentage, no solver. |
| `--game-dir <dir>` | `Balatro.love`, if the game isn't in the default Steam folder. |
| `--no-dock` | No Dock icon; only the hotkeys control the app. |
| `--record-key <key>` | Toggles whether screen recorders (OBS, QuickTime) can see the overlay (default `ctrl+opt+r`; also in the Dock menu, with a checkmark). Off by default; the choice is remembered. |

## How the solver is called

| Situation | What runs |
|---|---|
| The hand holds a winning set (an edge of the deck's `.prob`) | Nothing: play it, 100%. |
| 0 discards left, no winner | Nothing: "No winning hand", 0%. |
| 1 discard left | `v2 race 1 0`: exact V1 (milliseconds). |
| 2–4 discards left | `v2 race d …` with the settings of `HANDOFF.md` section 13 (`COND=1 RACE_BUDGET RESCORE=-1 RESCORE_IN=4 RACE_SH=1 RACE_CV=1 RACE_ADAPT=1`, light inner level, all cores). The percentage is the re-scored, unbiased estimate (see `HANDOFF.md` 7.4 for accuracy). More than 4 discards are solved as 4. |

The draw pile goes in as `R` (`RACE_R=1`, so mid-round states work), taken from the View Deck table, or
inferred at the start of a round. Decks map to `cache/Standard.prob` (also Painted, with its 10-card hand),
`Abandoned`, `Plasma` and `Checkered` (second copies in the club/diamond slots). Erratic: the problem is built from hand + draw pile at each scan (`erratic/mkprob`) and solved by `v2e`; build both with `erratic/build.sh`.

## What it reads

Everything comes from the screenshot; the game's own sprites and font are loaded from the Steam
install at runtime (nothing is bundled).

| Item | How |
|---|---|
| Deck | The draw pile is compared with every deck back in `Enhancers.png`. |
| Hand | Each card's grey left border is found as a long tilted line; the card's top-left corner is straightened and matched against all 52 card sprites (normal and high-contrast). Left to right. |
| Hand size | The `8/8` label under the hand (Vision OCR). |
| Discards, hands | The numbers under "Discards" and "Hands" (Vision OCR). |
| Remaining cards | **Hover the deck when you press the key**: the View Deck table is read cell by cell. Without it, if nothing has been drawn beyond the opening hand (`44/52` + hand = 52), the pile is the full deck minus the hand; otherwise it is carried over from the previous scan when the screenshots show that nothing changed, or that exactly one discard was made and it was the advised one (kept cards still in hand, counter down by the cards drawn); failing all that it is reported as unknown. |
| Overlay position | The `0/2` consumables counter (Vision OCR); the font is the game's `m6x11plus.ttf`, sized to match. |

The last screenshot and what was read from it (with warnings and debug lines) are saved to
`~/Library/Application Support/BalatroOverlay/last.png` and `last.json`. If a card is misread, those two
files show why.

## Testing without the game

```bash
BalatroOverlay parse shot.png              # JSON of what was read
BalatroOverlay preview shot.png out.png    # same, plus the overlay drawn onto the screenshot
```

## Code

| File | What |
|---|---|
| `Sources/main.swift` | App delegate, hotkey → capture → parse → solve → overlay; CLI modes. |
| `Sources/Capture.swift` | ScreenCaptureKit: the Balatro window if visible, else the display under the mouse. The overlay is never captured. |
| `Sources/HotKeys.swift` | Global hotkeys (Carbon `RegisterEventHotKey`, no Accessibility permission needed). |
| `Sources/Settings.swift`, `Sources/SettingsWindow.swift` | Saved settings and the Settings window (SwiftUI). |
| `Sources/Overlay.swift` | The click-through panel (screen-saver level, joins all Spaces including full-screen ones). |
| `Sources/Parser.swift` | Screenshot → `GameState`. |
| `Sources/Assets.swift` | Loads sprites and the font from the game install. |
| `Sources/Model.swift` | `Card`, `GameState` (also the JSON format). |
| `Sources/Solver.swift` | `V2Solver` (screen state → masks → `v2`), `RandomSolver` (placeholder). |

## Limits

- Tested on one full-screen screenshot (2000×1290, plus copies rescaled to 3024×1964 and 1512×982).
  Windowed mode, other aspect ratios and enhanced/edition cards (stone, foil, …) are untested.
- A card being dragged or hovered (enlarged) can be misread; keep the mouse on the deck.
- Parsing takes about 1.2 s on an M4 Pro (most of it OCR and corner matching).
- The solver models only the round-1 Small Blind (target 300, no jokers, base hand levels).

## Testing the screenshot reader

`testing/run_game_test.sh <outdir> [cases per size] [sizes] [seed]` runs Balatro (Steam copy, with lovely) on a
throwaway profile with a test-only mod (`testing/mod/OverlayTest`, inert unless the script starts it). It plays
random round-1 states (all decks unlocked in that profile, high contrast on/off, mid-round discards, raised
cards, View Deck table shown or not) and writes `case_NNN.png` plus the true state `case_NNN.json`.
Then `BalatroOverlay check <outdir>` parses every screenshot and reports each field that differs.

```
testing/run_game_test.sh /tmp/gt 4 1512x945,1024x640
BalatroOverlay.app/Contents/MacOS/BalatroOverlay check /tmp/gt
```
