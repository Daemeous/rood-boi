# Ability previews: looping clips on the modern detail cards (2026-12-11)

## Why

The owner wants a short looping clip of a spell, break art or battle ability in action at the top of its detail card in the
modern menus, the way some modern games' skill screens show a move before you pick it. Seeing what something does beats reading
one line about it. The owner approved a mockup of the Magick card with the clip (2026-12-11).

## Goals

- Each spell, break art and battle ability (about 110: ~40 spells, ~40 break arts, ~30 battle abilities) has a 3-second clip
  that loops on its detail card in the modern Magick and Abilities tabs.
- Clips are made on the player's own machine from their own game files. The repository and releases never carry game footage:
  it would be Square Enix's art, and the repository is public and CC0.
- Making them never runs during play. It's a separate step the player starts, which takes about 10–15 minutes and shows
  progress.
- Until clips exist, or for any clip that failed, the card looks exactly as it does today.

## Non-goals

- Live staging of a cast inside the card. Parked by the owner on 2026-12-11 as a later idea: interesting, but too much of a
  distraction from de-PS1 work.
- Clips in the classic menus.
- Sound in clips.

## Anti-goals

- Anything recorded or encoded while the player is playing, or a background job that competes with the game for CPU or GPU.
- Footage committed, bundled, or sent anywhere.
- A missing clip that shows a broken or black box instead of today's card.

## Approaches considered

| Approach | Trade-off | Decision |
|---|---|---|
| **Record in a separate step, store as video** | Reuses the test tools' cast harness; needs a codec; ~20–35 MB on disk | **Chosen** |
| Record in the background while the game runs | No waiting step, but competes with play for CPU and GPU | Rejected by the owner (performance) |
| Render live in the card | No storage or waiting, but staging a real cast without touching the save or battle state is a big job | Parked |

Storage options for the recorded clips (3 s at card size, ~110 clips; measured raw frames: 98 frames × 215 KB per cast):

| Format | All clips | Note |
|---|---|---|
| Raw frames | ~2.3 GB | Not viable |
| Lossless frames, no new library | ~400–500 MB | Too big |
| **AV1 via libaom** | ~20–35 MB (estimate) | Recommended: one BSD library for both encode and decode, CMake, builds without assembly on every platform |
| VP9 via libvpx | ~25–40 MB | Awkward Windows/MSVC build |
| Animated WebP via libwebp | ~150–250 MB | Simplest build, but stores near-whole frames |

**Decided (owner, 2026-12-11): vendor libaom** into `pc/third_party/`, built without assembly where needed so every platform builds it.

## What the owner decided

- The clip sits at the top of the detail card, full card width, above the name and costs, and loops while that entry is
  highlighted (mockup: Magick › Sorcery › Lightning Bolt).
- Clips are made in a separate step, never during play: from the first-run setup's step 4
  ([2026-12-11-first-run-setup-design.md](2026-12-11-first-run-setup-design.md)), from Options ("Make previews"), or from a command.
- The setup screen depends on that design for where the step starts. A command-line entry can land before the setup screen does.

## How it works

- **Recorder:** a separate headless process of the game (the same executable with a recording flag), started by the menu
  button or the command. It never shares a process with play. It reuses the cast harness `build_compare.py --casts` drives today
  (`ROOD_CAST_ONLY`, the fixed test room, kept frames), moved from Python into the recorder so players need no Python.
- **Staging per kind:**
  - Spells: cast in the fixed room as the spell comparison does (45 casts take about 95 s today).
  - Break arts and battle abilities need an enemy and a weapon of the right type: the recorder stages a fight from a fixed
    state (as the effects lane's enemy refill does) and triggers the art or ability.
  - Teleport and other non-combat magick get no clip; the card stays as it is.
- **Framing:** a fixed camera per kind, so Ashley, the target and the effect are in frame. Rendered at the card's size × 2 for
  sharpness, at a fixed 30 fps, with the owner's look settings (lighting, AA), not the test defaults.
- **Storage:** one file per entry under the game's folder (`previews/<kind>/<id>.<ext>`), plus a small index with the game
  build and settings it was made with. A clip from an older build is still shown; "Make previews" offers to remake old ones.
- **Playback:** the modern card decodes its clip on a worker thread into a texture ring and loops it. Only the highlighted
  entry's clip is decoded, so there's no cost when no card is open.
- **Progress and cancelling:** the recorder reports progress (clip n of m, current name) to the menu or terminal. Cancelling
  keeps finished clips, and the next run continues where it stopped.

## Calls made after review (the coordinator's, for the owner to check)

- **Renderer:** the recorder uses the full Vulkan renderer offscreen, as the test runner already does, with the player's own look
  settings, so a clip matches what they see. The 10–15 minute budget includes encoding; recorder progress reports both.
- **Which entries:** clips are made for every entry. A card plays one only for entries the menu already shows (learned spells,
  arts and abilities), so nothing unlearned is revealed in play.
- **Saves:** the recorder builds its own game state in memory from a fixed starting state, and never reads or writes save files
  or settings. If an art can't be staged that way, it's skipped and logged, never staged from a save.

## Left to the builder

- Card-size and texture formats, the decode thread design, and the index format.
- The per-kind staging details (which enemy, which room state), as long as every art and ability that can be performed shows in
  frame.
- The command's name and flags.
- Proof: a test that records three clips (one per kind) headless and checks they decode and loop; a test that a card with no clip
  draws exactly as today; real-play screenshots of a card playing its clip at 100% and 150% interface size; CPU and GPU cost of
  playback measured with the menu open.
