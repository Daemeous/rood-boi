# T21: native movie playback (plan, 2026-12-05; not started)

Companion to PS1_Ties.md T21 and [2026-12-02-streams-host-path.md](2026-12-02-streams-host-path.md) (design A, built) and
[2026-11-29-t9-disc-assets.md](2026-11-29-t9-disc-assets.md) ("Streams by asset": the drive is gone, the movie names `VS_TITLE_STR_ASSET`).
Measured on t9-streams after the drive's removal. Principle: nothing is done "the way the PS1 did it"; the movie is an asset the host plays.

## What is left of the PS1 in the movie, from the code

| Tie | Where | Size |
|---|---|---|
| The picture is a 1024x512 halfword surface holding RGB rows in the old VRAM packing; the display is told it is 24-bit (`pc_display_rgb24`) and the presenters unpack it | `movie.c` `pack_surface`/`pc_movie_surface` (2 MB bss, a hash to rebuild it after a state), `boot_runtime.c` (8 sites: `present_vram`, `display_pixel`, the screenshot reader), `gl_present.c` (shader branch `rgb24`, uniform, widescreen guard, 4 sites), `vk_present.c` (push constant, 3 sites), `present_header.[ch]` (a header field), `boot_sdk.c` (`PutDispEnv` isrgb24), `boot_window.c` | about 250 lines across 8 files |
| The game's loop runs the movie: `pc_movie_play(poll, unmask, shown_at, 0x8F5, Start\|Circle)`, one vsync per iteration, frames taken by blocking `pc_vblank_wait` | `22C.c` `_initIntroMovie`..`_playIntroMovie` (70 lines), `movie.c` `pc_movie_play`, `take_frame` | 70 + 60 lines |
| The game's heap holds the movie's 0.84 MB work area (Huffman table 70 KB, 6 frame slots 194 KB, codes 143 KB, two RGB pictures 430 KB) so a state carries it | `pc_movie_work_size`, `work_t` | 40 lines |
| Timing is the drive's: 150 sectors a second from the vsync tick, 10 sectors a frame, frame k shown a vsync after sector `10(k+1)` | `movie.c` `pc_movie_tick`, `deliver_sector` | 30 lines |
| The Huffman step is Sony's `DecDCTvlc2` translated and the game passes its own table builder in | `str_decode.c` (298 lines), `22C.c` passes `DecDCTvlcBuild` | 300 lines; keep (it is the reference picture) |
| Audio: the movie's XA goes through the SPU's CD input with the game's CdMix words, and the game stops it by `SpuSetCommonMasterVolume` | `movie.c` `deliver_sector`, `xa_audio.c` | stays until T18 decides the mixer |
| No settings: the 15 fps 320x224 picture is scaled by the display chain's own filter | n/a | n/a |

Not a tie any more (done 2026-12-02 and 2026-12-05): no drive, no ring, no MDEC, no VRAM strips, no sector numbers, sync or header.

## Steps (each lands alone; proof = the picture and sound equal what the step before gave)

| # | Step | Size, agent time | Proof |
|---|---|---|---|
| M1 | **An RGB input to the presenters.** The movie's `shown` picture (320x224 RGB8) is a host texture with its own present path: the present header carries a movie slot (pointer, size, generation), the GL and Vulkan present shaders sample it as an ordinary picture (nearest or bilinear), `pc_display_rgb24`, the packed surface, `pack_surface`, `pc_movie_surface`, `isrgb24` in `PutDispEnv`, the widescreen guards and the shader branch go. The screenshot and CPU readers (`display_pixel`) read the picture directly. | about 250 lines touched in 8 files, 0.5 to 1 day | `stream_smoke --full` digests (6 intro pictures) equal; a new RPC `present_dump` of every presented frame hashed old against new, bit for bit; GL and Vulkan; `movie_smoke`, `movie_resume_smoke` |
| M2 | **The movie is a presenter source, not a game loop.** `pc_movie_play`'s blocking loop becomes a per-vsync call (`pc_movie_step`) the title's own frame loop makes; the game's words (the 0x8F5 stop, the 4401 limit, Start/Circle skip) stay in `22C.c` as arguments to the start. The frame index is a function of the game's tick (`floor(k * 4.0)`: frame k at the 60th-field clock), so a presenter at the display rate shows the same frame until the next one is due (`movie_hold`), with no interpolation. | about 200 lines (movie.c, 22C.c, the presenter's frame table), 1 day | frame index per game vsync equal old against new (hash of `shown_hash` per vsync, all 4401); `title_fade_smoke`, `skip_intro_smoke` (Start reaches the title in the same vsyncs), `snapshot_equivalence` with a state taken in the movie (new case) |
| M3 | **The work area leaves the game's heap.** The Huffman table, ring and pictures are host memory; the state carries the stream position (frame, sector index, fraction) and the picture is decoded again from the stream on resume (sectors are addressable: seek to the frame's first sector, decode, no ring saved). A 0.84 MB heap block and `pc_movie_work_size` go; the state file shrinks by the same. | about 120 lines, 0.5 day | `movie_resume_smoke` (state in the movie resumes at the same frame with sound), `engine_rewind_smoke`, state file size before and after |
| M4 | **Settings.** `movie_filter` (nearest, sharp bilinear, linear), `movie_scale` (fit 4:3, fill), `movie_hold` (hold at the display rate, the default; nothing else) in project_settings, the dev panel and the settings RPC; the defaults reproduce today's picture exactly. Tunable, not hard-coded. | about 150 lines, 0.5 day | defaults: M1's digests; each setting read back and visible in a screenshot; settings RPC test |
| M5 | **Decode off the game thread** (optional, only if a measure asks for it: today a frame's Huffman + IDCT is `take_frame` in the game's vsync): a worker decodes the next frame from the assembled sectors; the picture handed over at the frame's due tick, so nothing visible moves. | about 150 lines, 0.5 to 1 day | the same digests under `ROOD_RENDER_THREAD` modes and a loaded host (`render_jitter`-style CPU burners); frame times before and after |
| M6 | **Replace the movie by name (design B).** `movie_replace`: a file in the plugins' folder with the asset's name (a re-encoded or upscaled movie the player made with tools of their own) is played instead; needs a decoder library, the owner's choice first (see the open questions). The tree's `TITLE.STR` stays the reference B's output is compared against. | converter script + lookup 1 day after the library is chosen | a replacement and no replacement give the same state; the picture comes from the replacement |

Total A (M1 to M4): about 2.5 to 3 days; M5 and M6 on request. M1 is the one that removes the last PS1 packing and unblocks the others.

## What does not change (and how it is held)

- The sound: the recorded wav of the intro stays byte-identical to the drive-era recording (the 15.6 MB wav of `stream_smoke --full`, kept as the digest `intro audio 897b8a11f51e`).
- The game's state: frame k at the same vsync, the stop at 4401, Start skipping in the same vsyncs; `build_compare --states --menus title,opening_quote` equal.
- No game data in the repository: every proof reads the user's tree or image (`ROOD_ASSETS=files`, no image with `ROOD_DISC` a missing file).

## Open questions for the owner

1. M6: which decoder (dav1d, libvpx, an MPEG-1 only pl_mpeg), or does a converted file stay out of the game and only the host's own decoder play it? Nothing is added or downloaded without approval.
2. M2: is holding frames at the display rate enough, or should an optional motion interpolation exist (a setting, off by default)?
3. The movie's XA into the SPU CD input (today, exact) or a host mixer channel with the game's two volume words wired (cleaner, waits for T18's decision)?

## Status

**M1 done (2026-12-05).** `pc_movie_picture()` is a 320x224 RGB host copy (`movie.c`; the 1024x512 packed surface, `pack_surface` and `pc_movie_surface` are gone); `pc_display_rgb24` is `pc_display_movie` (header field `display_movie`); `PutDispEnv` no longer reads `isrgb24` (it clears the flag: the picture is on show until the game's next display environment, as before). GL: a `movie` RGB8 texture on unit 1 and a one-line fetch in the present fragment shader; Vulkan: an `R8G8B8A8` image as binding 1 of the vram pipeline's descriptor set (`present_vram.frag`), the picture expanded to RGBA in the staging copy; the CPU screenshot reader (`display_pixel`) copies the picture's bytes. Proof: the presented image (`present_dump`, the window's 960x720) at vsync 1100 of the intro, old build against new: 0 pixels differ, Vulkan and GL; `stream_smoke --full` intro digests (6 pictures and the audio) equal and the intro wav byte-identical (`cmp`); `movie_smoke`, `movie_resume_smoke`, `post_smoke`, `title_fade_smoke`, `skip_intro_smoke`, `snapshot_equivalence`, `stream_smoke` pass.

**M4, the filter (2026-12-05).** Setting `movie_filter 0 | 1` (settings file, settings RPC through the int table, dev tools Graphics panel; header field `movie_filter`): how the presenters sample the picture, 0 nearest (default, the original's pixels), 1 bilinear (GL sampler parameter, Vulkan `vk.linear`; both shaders `texture(movie, uv)`). Proof: at the default the presented image at vsync 1100 equals the build before, 0 pixels differ in Vulkan and GL; with 1 about 77 % of the window's pixels change (max 59 and 78 of 255), as a 3x bilinear upscale should. Not built: `movie_scale` (fit / fill) and `movie_hold`: the picture already holds between frames (it changes every 4 game vsyncs and the presenters show the last one), so `movie_hold` has nothing to choose until M2; `movie_scale` fill needs the presenter's 4:3 view rule for a movie, left for the owner's look at it.
**M2 and M3, not done, and why.** M2 (the movie as a per-vsync presenter source) means the title program's flow (`_initIntroMovie`, `_playIntroMovie` returns only after the movie's 0x8F5 vsyncs, then the title menu starts while the movie's sound goes on) must become a state the title steps each frame: a rewrite of the title's start-up in 22C.c with no visible gain (the holding it was meant to bring exists). M3 (the work area out of the game heap, the picture decoded again on resume) changes the saved state's content and is only a size win (0.84 MB); both want the owner's go-ahead before the state format moves.

