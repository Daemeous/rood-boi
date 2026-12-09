# Off the PS1: what to do next for the most velocity (2026-11-29)

The dependency order in [2026-11-08-off-the-ps1.md](2026-11-08-off-the-ps1.md) says what *can* start. This note says what
*should* start, given where each tie stands three weeks in. Statuses come from the lint (`ps1_address_lint.py`), the plans and
main's history, not from the tie map's table (corrected in the same change).

## Where each open tie stands

| Tie | State on main (e7bab1920) | Left |
|---|---|---|
| T5 VRAM | Textures and palettes native (`tex_provider`); the game's reads served by windows; CPU rasterizer gone | Delete the array: halfword read API, state restore through the provider, seven frame reads to the capture, MoveImage/digest/null renderer. About 10 to 15 h |
| T1 loop and thread | `render_thread` exists (R4e): mode 2 runs the renderer on its own thread with no direct hook over 28 suites (2026-11-14). Off by default | Item 7 (snapshot, rewind, photo, reload drain and resync under mode 2), item 8 (jitter smoke at real scheduling, TSan), re-proving on today's main (two weeks of renderer work since), then on by default |
| T2 display rate | In-betweens exist for native 3D, paced to the display | R5: logic at its fixed rate, everything else presented at the display's rate. After T1 |
| T23 threading | Sound off the game thread (T18b); renderer thread built | Follows T1 |
| T6 4:3 display area | Widescreen is a set of fixes | Large; edits the renderer files T5 is in now |
| T4 / T8 packets, 2D | No packets or ordering tables (`gpu_packet_writes` 0, `ordering_table` 0); `lift_bridge` 3 | Small remainder, rides along with T6 and T5 |
| T10 overlays | Code native, restart table carries each file's first sector, `pad_overlay` 56 | Overlays as modules with explicit reset; tables our own data |
| T9 disc reads | Sector reads through the PS1 load queue | Reads by asset. Needs T10 |
| T19, T21, T18a | XA audio, STR movies, sound samples from the disc | Follow T9 |
| T22 saves | Memory-card images | The storage container (#38 work) is the first piece; new load/save screens wait on the owner's design |
| T12 / T13 / T15 / T14 / T17 | RAM block gone, guest pointers 0, PS1 addresses 0, scratchpad 0, state format 3 | Fixed game heap; `byte_offset_access` 346, `zig_raw_memory` 559; names (`unnamed_symbol` 7471, `unnamed_field` 11276) improve as code is reworked, not as a pass |
| T11 build ties, T16 SDK/BIOS | PS1 symbol map and executable still read by the build | Last |

## How the open ties were scored

Each tie, for its remaining work:

- **Unblocks**: ties that cannot start or finish without it, counted through the chain.
- **Tax**: what it costs every other change while it exists (extra paths to keep correct, test time, state size, checks).
- **Rot**: whether finished-but-unused work decays while it waits.
- **Feel**: what a player notices when it is gone.
- **Collides**: the work it cannot run beside (same files).

| Tie | Size left | Unblocks | Tax now | Rot | Feel | Collides with |
|---|---|---|---|---|---|---|
| T5 finish | 10-15 h | T6, T1 item 2's last fences, T17 (smaller states), deletes the second texture path | High: two texture stores kept in step; array in every state and digest | Low | Low | T6, T1 (renderer files) |
| T1 finish | ~1 week | T2, T23, T20b, the rest of T18b | Medium: every renderer change can add a direct hook, and nothing runs mode 2 on landing | **High**: mode 2 untested for 15 days of renderer work | **High**: a renderer stall stops costing a game frame | T5 (hw_cmd, renderer_rq) |
| T2 | 2-3 days after T1 | none | none | none | **Highest**: menus, HUD and effects at the display's rate | T1 |
| T10 | ~1 week | T9, T19, T21, T18a, T11 (five ties) | Medium: overlay statics restarted and saved by table | Low | None directly | Nothing in the renderer |
| T9 | ~1 week | T19, T21, T18a, T16's CD part | Medium: every test and every player needs the disc image | Low | Faster loads | T10 |
| T24 | ~2 to 3 weeks of agent time: census and sky 2 to 3 days, shared effect helpers and the first plugins ~1 week, the long tail of renderers and weather ~1 week (rough; nothing tried) | photo mode's exit from the replay path; T2 for effects | Medium: effects stay on the PS1 path, photo mode re-runs the game per picture | Low | **High**: spell effects and weather at the display rate, photo mode's free camera | T4/T8 item code |
| T6 | large | none left | Medium: each widescreen fix is a special case | Low | Medium | T5 |
| T22 | medium | none | Low | Low | Saves stop looking like cards | Storage work (same files) |
| T19, T21, T18a | medium each | T16 | Low | Low | Movies (T21) | T9 |
| T11, T16 | medium | none | Low | Low | None | Everything (last) |

## The order

Two tracks that never touch the same files, so two workers can run them at once:

**Renderer track** (the critical path for feel): T5 finish → T1 finish (re-prove mode 2 on main, items 7 and 8, on by default)
→ T2 (R5) → T6.

**Data track** (the longest chain by size): storage container (#38, the start of T22) → T10 → T9 → T21 → T19 and T18a → T11.

**Effects track** (T24, new 2026-12-04; touches the effect plugins and the sky, not the renderer files T5 and T1 are in, so it can run beside either track once T2 starts): census and sky first, then the shared helpers and plugins by weight.

T16 and the naming remainder of T13/T15 are last, or ride along with the work that touches each file.

Why this order:

1. **T5 first on the renderer track** because it is nearly done, it removes the largest tax, and T1's thread is simpler without the
   array (one less store to fence).
2. **T1 next, and re-proved soon even before T5 lands.** Its finished parts rot: mode 2 has not run on landing for two weeks while the
   native renderer work (K6 to K9) changed the paths it fences. A test-only run of the mode 2 suites on today's main costs little CPU
   and says whether items 2 and 3 still hold. If they do, T1 is about a week from on by default.
3. **T2 straight after T1**: it is the change a player feels most, and it is small once the thread exists.
4. **T10 now on the data track**, not after the renderer track: it unblocks the most ties, collides with nothing in flight, and
   its chain (T10 → T9 → T21) is long enough that starting it late would make it the critical path.
5. **T6 last on the renderer track**: it shares files with T5 and T1 and unblocks nothing.

## Photo mode (2026-12-04)

The retained scene landed on the photo branch during December 2026. The
paragraph below records the earlier replay path. See [Native Rendering](../Native_Rendering.md)
for the current renderer.

Photo mode's camera moved below the display rate because each picture re-runs the game's frame. It is fixed by the tracks above,
not by its own: [Photo mode as a consumer](2026-11-08-off-the-ps1.md) lists what a held frame draws (measured) and which track
makes each part native. The track that moves it most is T24, native effects, sky and weather (the only game-built scene content
of any size: up to 256 of a 410-item frame while a spell plays), then T1 (its item 7 fences photo's rewind)
and T2 (R5's presenter is the machine a photo picture needs).

## A cheap check worth doing first

Re-run the render_thread 2 suites (`ROOD_RENDER_THREAD=2 python3 pc/tests/run.py <suite>` over the 28 suites named in the T1 plan's
R4e status, plus `hw_calls_smoke`) on main, one at a time on two cores. A clean list means T1 is where its plan left it; any direct
hook it names is new work K6 to K9 added.
