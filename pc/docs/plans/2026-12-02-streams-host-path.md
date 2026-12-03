# T19 / T21: movies and XA without the emulated drive (design, 2026-12-02)

Companion to PS1_Ties.md T19 and T21 and [2026-11-29-t9-disc-assets.md](2026-11-29-t9-disc-assets.md) (step 5f: the drive serves both streams from the
extracted tree, so a run needs no disc image). Step 1 (the movie half of A) is built (see "Status" at the end); the ending's XA is still the drive's. Measured on the data-streams branch.

## What plays today, from the code

- **Two streams, nothing else.** `MOV/TITLE.STR` (11216 sectors, 320x224, 10 sectors a frame at 150 sectors a second = 15 frames a second, XA
  audio interleaved) and `ENDING/ENDING.XA` (33264 sectors, audio only; `vs_main_streamXa`, the only XA caller). CD-DA is unused.
- **Movie path.** `22C.c` (`_initIntroMovie`, `_playMovie`, `_decodeNextMovieFrame`, `_decDCToutCallback`, `_waitForFrame`) asks the drive for the
  stream (`DsRead2`), takes frames from the ring (`StGetNext`), runs the Huffman step (`DecDCTvlc2`, in `mdec.c`), feeds the macroblocks to the MDEC
  (`DecDCTin/out`, 24-bit strips) and `LoadImage`s them into VRAM; the display is switched to 24-bit (`pc_display_rgb24`). The game stops the movie by
  time (`VSync - _introMovieDisplayedAt >= 4401`, 73.4 s of a 74.8 s file), Start skips, `_stopIntroMovie` mutes and unsets the ring.
- **XA path.** In real-time ADPCM mode the drive hands each audio sector to `xa_audio.c` (decode, resample to 44.1 kHz) which feeds the software
  SPU's CD input; the game's volume and fade calls (`DsMix`, `vs_audio_controlSetDiscVolume/FadeDiscVolume`, `SpuSetCommonMasterVolume`) shape it.
  `main.c`'s `vs_content_updateDiscCommands` is the game's state machine around it (start, loop point, fail-and-retry by frame duration).
- **Size of what is PS1-shaped:** `cd_drive.c` 578 lines (about 380 are the St* ring and the stream tick), `mdec.c` 486, `xa_audio.c` 113.

## The two ways, and the one to build first

**A. Decode at run time outside the drive, with our own decoder (recommended).** A host stream player reads `TITLE.STR` / `ENDING.XA` from the
catalog by asset (the tree's 2336-byte sectors: subheader says audio or video, the video sectors carry a 32-byte STR header and 2016 bytes of the
frame), assembles a frame's bitstream itself, decodes it with the existing Huffman and IDCT code of `mdec.c` (the same arithmetic, so the pictures are
the same bits), uploads RGB to a host texture and shows it as a full-screen quad the display chain scales like any picture; XA sectors go through
`xa_audio.c`'s ADPCM decoder into a host mixer channel (or, first, the SPU's CD input, so the game's existing fades are exact). Nothing converted,
no file the player has to produce, no dependency, no re-encode loss. The 15 fps picture can be shown at the display rate by holding frames
(the T2 presenter model: the game's tick decides which frame, a presenter shows it) and filtered nearest or sharp-bilinear (settings below).

**B. Convert once, play a modern file.** A local tool turns the tree's files into a standard container (a player's own, local conversion: the
owner's rule that only the player's files are used) so a modded or upscaled movie can be swapped in: AV1 or VP9 video, Opus or Vorbis audio.
Needs a decoder library at run time and an encoder tool at conversion time. Candidates only (nothing added or downloaded without the owner's
approval): decoders dav1d (BSD-2), libvpx (BSD-3), libopus (BSD-3), stb_vorbis or dr_libs (public domain / MIT-0), pl_mpeg (MIT; MPEG-1 only, so a
conversion target of MPEG-1 video + MP2 only); converter ffmpeg run as an external program the player installs (LGPL/GPL: never linked, never shipped,
never in the build). No GPL code may enter the repository. B is only worth it once A exists, as the way to *replace* the movie (an upscale made by
the player's own tools, found by name in the same place as the tree's file); A's decoder is the reference B's output is compared against.

## What it retires (A, in this order)

1. `22C.c`: the movie loop (`_playMovie`, `_waitForFrame`, the encoded/decoded buffers, `_decDCToutCallback`, the ring and Huffman calls)
   becomes one native call `pc_movie_play(asset)` plus the game's own timing words (frame count at the game's vsync, the 4401 stop, Start skip).
2. `mdec.c`: the DecDCT state machine and the VRAM strips go; the Huffman + IDCT remain as `pc_str_decode_frame` (so the picture stays identical).
3. `cd_drive.c`: the St* ring, `StGetNext`, `DsRead2`, `DsPacket` for streams, the tick's stream branch; what is left (commands for `vs_main_streamXa`) goes
   when step 4 does.
4. `main.c`: the XA state machine around the drive (`diskReadXaInit`, `diskStreamXa`, `diskCommandFailed`, `_diskPcmReadReady`) becomes
   `pc_xa_stream(asset, start, volume fades)`; the game keeps `vs_main_streamXa(...)` as the call and its fades.
5. `xa_audio.c`: the resampler and the SPU CD-input feed stay or move to the host mixer (T18's decision).

## Behaviour that must not change

- **Timing:** one picture per 150-sectors-a-second frame period as now: frame n at tick `floor(n * 4.0)` (the drive's 59.94-field clock, 10 sectors per
  frame); the stop at 4401 vsyncs, Start skipping, the title's fade after it, and `_introMovieDisplayedAt` are the game's code and are untouched.
- **Fades and volume:** the movie's sound ends through the game's `SpuSetCommonMasterVolume(0)` in `_stopIntroMovie`; the ending's through
  `FadeDiscVolume`. Feeding the SPU CD input keeps both exact; a host mixer channel needs the same two controls (a gain it sets from the game's volume
  words).
- **Save states:** the stream position (frame, sector) is state; a state taken mid-movie resumes by seeking the stream to its sector (cheap: sectors are
  addressable), so no ring is saved.
- **Skipping:** `skip_intro` already bypasses the movie; Start during it must reach the title menu within the same vsyncs as now (`movie_smoke`).

## Settings and tunables (data + dev panel + RPC)

`movie_filter` (nearest / sharp bilinear / linear), `movie_scale` (fit 4:3 / fill), `movie_hold` (frames held at the display rate; no interpolation of
the 15 fps picture unless the player asks), `movie_replace` (B: a path or a name in the plugins' folder). Defaults reproduce today's picture.

## Proofs

- Pictures: the sampled movie frames (`stream_smoke`'s digests, then every frame by RPC `present_dump`) equal old path against new, bit for bit.
- Audio: the recorded wav of the intro and of the ending's first minutes byte-identical (`build_compare --audio` style, `stream_smoke`'s digests).
- Timing: `movie_smoke` (Start to the title in the same vsyncs; the picture-change count), `skip_intro_smoke`, `title_fade_smoke`, `ending_smoke`,
  `snapshot_equivalence` / `snapshot_resume_smoke` with a state taken during the movie (new), `engine_rewind_smoke`.
- No image: the same runs with `ROOD_DISC` pointing at nothing (this is `stream_smoke` as of step 5f).

## Estimate (agent time)

A: the movie 1 day (decoder carve-out, texture present, game call, proofs), XA 0.5 to 1 day (state machine, fades, ending proof), cull 0.5 day. B: a
converter script and a replacement lookup 1 day once an owner-approved library is chosen; the choice itself (licence, build, size) is the open
question. Total A about 2.5 days.

## Open questions for the owner

1. A only, or A then B? (B adds a library and an external converter.)
2. XA into the SPU CD input (exact, keeps T18 as is) or a host mixer channel now (cleaner, needs the volume words wired)?
3. Is a 15 fps picture shown at the display rate by holding frames enough, or should a motion-interpolated option exist?

## Status (2026-12-02, host-streams)

Built: A for the movie. `pc/src/movie.c` is the host stream player (catalog sectors, the 150-sectors-a-second clock from the vsync tick, XA through
`xa_audio.c` with the game's `DsMix` attenuation, whole-frame assembly, the game's frame/vsync rhythm reproduced), `pc/src/str_decode.c` the
carved-out Huffman + IDCT (the MDEC chip's arithmetic, 24-bit only). `22C.c` calls `pc_movie_start`, `pc_movie_play(poll, shown_at, 0x8F5, Start|Circle)`
and `pc_movie_stop`; its ring, buffers, strip callback, `_playMovie` and `_waitForFrame` are gone. Culled in `cd_drive.c`: DsRead2 and the whole
St* ring (about 270 lines); `mdec.c` became `str_decode.c` without the MDEC state machine, strips, callbacks and the 4/8/15-bit modes;
`movie_probe.c` (32-bit-only, tested the removed API) is gone.
The picture does not go through VRAM: no LoadImage strips, no `isrgb24` DISPENV. Still PS1-shaped: the presenters' 24-bit mode (the host sets
`pc_display_rgb24` and hands them `pc_movie_surface`, a 1024x512 halfword surface holding the RGB rows in the old packing); retiring it needs an RGB
input in the GL and Vulkan present shaders. The save state carries the stream position and pictures (they live in a game-heap work area plus a
small host struct); the packed surface is rebuilt from the picture by its hash.
Not done: the ending's XA state machine (steps 3-4), settings (`movie_filter` etc.: the default picture is unchanged and nothing needed them),
option B.
