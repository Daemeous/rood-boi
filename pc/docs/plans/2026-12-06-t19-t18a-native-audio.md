# T19 and T18a: native streamed audio and sound samples (plan, 2026-12-06, survey and A0–A2 done)

Companion to PS1_Ties.md T18, T19, T21, [2026-12-05-t21-native-movie.md](2026-12-05-t21-native-movie.md) and the T9 plan
([2026-11-29-t9-disc-assets.md](2026-11-29-t9-disc-assets.md), the load queue's slices belong to another worker).
Principle: the game's mechanics and timing stay; what is PS1-shaped about *how the bytes become sound* goes. Nothing is added or downloaded (no decoder library).
This plan covers what is after the bytes arrive: decoding, mixing, streaming, state, and how assets are named. The queue's calls stay with T9.

## How sound works today (read from the code)

- **The sound thread (T18b).** `audio_output.c`: with a device an audio thread runs `pc_audio_slice` (one 240 Hz driver tick, the register sync, one tick of
  software-SPU output) whenever less than `audio_latency_ms` is queued. One recursive lock (`pc_sound_lock`) guards the driver's state and the SPU; game-thread SDK
  calls (`SpuWrite`, reverb, `CdMix`, `pc_spu_push_cd`) and the commands hold it. Without a device (tests, `ROOD_AUDIO=wav:`) the sound is clocked by the game's fields (4 slices
  per field on the game thread), so a headless run depends on the frame count only. That determinism is what the audio proofs rest on.
- **The chip.** `pc/third_party/psycross-audio` (MIT, reverb and noise clean-room) renders 24 voices from a 512 KB SPU RAM, live-decoding PS1 ADPCM from the address in each voice's register;
  the driver (`25AC.c`, the game's own AKAO sequencer) writes the register page `pc_spu_regs` directly; `audio_spu.cpp` mirrors it into the core (`pc_spu_sync_registers`).
- **Samples.** A bank is an "AKAO" file: header, an instrument table (`FSoundInstrumentInfo`: start/loop addresses relative to the bank, fine tune, ADSR) and the raw ADPCM payload.
  Loaded by the game's queue into the heap (`vs_main_cdEnqueue`), then `vs_audio_samplesLoadMusicBank/LoadBank/LoadSoundEffectBank` (`25AC.c`) pick a destination in SPU RAM
  (`...ChooseMusicBankDestination`, `...ChooseSoundEffectBankDestination`), relocate the instrument table by that address (`Sound_CopyAndRelocateInstruments`) and upload the payload through
  `SpuSetTransferStartAddr` + `SpuWrite` + a completion callback and the `_isSpuTransfer` flag (`_writeSpu`, `_waitTransferAvailable`). On the host a transfer finishes before `SpuWrite` returns,
  so the flag and callback are a PS1 ritual with no content. File ids come from `_soundAssets`, `_soundFileSizes`, `_soundFileMap`, `_musicAssets` (main.c, `VS_WAVExxxx_DAT_ASSET`).
  `vs_main_processSoundQueue` polls the slot (Loaded -> upload -> `vs_sound_spuTransferring`) and frees it.
- **Streams in the SPU.** Cutscene sound and long effects (`vs_audio_controlStartCutsceneStream`, `Sound_Cutscene_*` in `25AC.c`) are double buffers in SPU RAM refilled by the
  SPU address interrupt (`SpuSetIRQ`, `audio_libspu.c`) with `SpuWrite` of chunks from game memory. That is PS1 plumbing for "play this stream".
- **XA.** `xa_audio.c`: `pc_xa_decode_sector` (psx-spx XA-ADPCM, bit-exact), the CD mixer words `CdMix` (4 attenuation bytes, `pc_xa_attenuation`), Catmull-Rom resample 37.8/18.9 kHz to 44.1 kHz,
  push into the SPU's CD input (`pc_spu_push_cd`; the core applies the CD volume and enable bits the driver writes; `vs_sound_setCdVol`). Two sources: the ending's music
  (`pc_xa_stream_*`, 75 sectors a second from the vsync tick) and the intro movie's audio sectors (inside `TITLE.STR`, 150 a second, `movie.c`). Nothing else uses XA (T19 evidence).
  The sector clock is the game thread's vsync tick, so XA audio reaches the SPU in per-field bursts with a silence lead-in (`pc_spu_cd_pending`) to absorb them.

## What is left of the PS1

| Tie | Where | Size |
|---|---|---|
| XA reaches the sound through the SPU core's CD input (already a host frame queue) with the CD volume/enable/reverb bits the driver writes and `CdMix` as four attenuation bytes | `xa_audio.c`, `audio_spu.cpp`, `vs_sound_setCdVol` | stays (T18's driver) |
| XA's clock is the game's vsync, not the audio's; samples enter in bursts and a lead-in | `pc_xa_stream_tick`, `pc_movie_tick` | 40 lines |
| The game's own stop/start of the music uses `SpuSetCommonMasterVolume` for the movie | `22C.c` `_stopIntroMovie` | 2 calls |
| Sample uploads as SPU transfers: start address, mode (DMA/IO), completion callback, `_isSpuTransfer`, `vs_sound_spuTransferring` | `25AC.c` (about 12 sites), `audio_libspu.c` | about 150 lines |
| Bank destination choice by SPU RAM address arithmetic | `vs_audio_samplesChoose*BankDestination` | 80 lines |
| Samples are PS1 ADPCM, decoded per voice each slice; the format cannot be replaced by a player file | `psycross-audio` core | design (B3) |
| Cutscene and effect streams through an SPU double buffer and the address IRQ | `25AC.c` `Sound_Cutscene_*`, `audio_libspu.c` `SpuSetIRQ` | about 400 lines |
| The sound file ids and sizes are tables in main.c (owned by T9's work) | `_soundAssets`, `_soundFileMap`, `_musicAssets` | data move, T9's |

Not a tie: no drive, no sector numbers, sync or header (done 2026-12-05); `SpuWrite` on the host is already synchronous.

## Steps (each lands alone; the proof is bit-exact audio where it can be)

Proof tools that exist: `stream_smoke --full` (digests of the intro/ending pictures and the recorded wavs: intro audio `897b8a11f51e`, intro wav 15,594,680 bytes, ending wav 46,298,376 bytes, `cmp`),
`heal_audio_smoke`, `room_entry_sound_smoke`, `ROOD_AUDIO=wav:` recordings of fixed vsync spans (field-clocked: deterministic), the state digests of `build_compare --states`.

| # | Step | Size, agent time | Proof |
|---|---|---|---|
| A0 | **A reference recording set.** Before touching sound: record with `ROOD_AUDIO=wav:` fixed spans on the old build (title menu 600 vsyncs, a New Game entry with room music, a fight with spells, an item/menu span, the intro, the ending) and keep their md5 as a test (`audio_golden_smoke`, digests in the test, no wavs in the repository). Every later step compares against it. | about 150 lines, 0.5 day | the test passes on main; its runtime under 10 minutes |
| A1 | **The ending's XA runs on the audio clock.** With a device, the stream player is stepped by the audio slice (`pc_audio_slice`, 75 sectors a second at the slice's own clock, under the sound lock) instead of the game thread's vsync tick, so a long or hitched game frame no longer starves the music (T18b did this for the sequencer; XA still arrives in per-field bursts from the game thread, and a stall longer than the CD queue's lead-in is a gap). Without a device the clock stays the field, so the recording is bit-for-bit what it is now. The stream position (asset, sector index, fraction, decoder history) is state, as now. The CD stage (the SPU core already mixes the CD input as a host frame queue with its own gain, CD volume, enable and reverb bit) stays: the driver writes those registers, so replacing the stage is T18's driver and not worth a step. The movie's audio stays on its video's sector clock (A/V sync is the game's frame, M2). | about 120 lines (`xa_audio.c`, `audio_output.c`), 0.5 day | A0 digests (ending span) and `stream_smoke --full` ending digests and wav `cmp` equal (field-clocked path unchanged); a new device-mode check: SDL dummy audio driver, the game thread stalled 300 ms mid-ending, an underrun counter of the CD queue (exposed by RPC) stays 0, where it counts on main |
| A2 | **XA replacement by name (no library).** `xa_replace`: a 16-bit PCM `.wav` (44.1 kHz stereo) in the plugins' folder with the stream asset's name replaces the audio of `ENDING.XA` or of `TITLE.STR`'s audio (the picture is the stream's; the sound is the file's, sample-synchronized to the sector clock by position). The stream stays the reference. A modern codec would be a separate decision (needs a library). | about 150 lines, 0.5 day | with no file the recordings equal A1's; with a file the recorded output contains the file's samples at the stream position (compare to the file); a replacement state resumes with the same audio tail (same sector clock) |
| B1 | **Banks are named and parsed on the host.** A `pc_sound_bank` module: `pc_sound_bank_load(kind, bytes, size, slot)` takes the file's bytes once the queue has them, validates the AKAO header, chooses the SPU destination (the same allocator, now one function with a name for each bank and a table of what is where), relocates the instruments into `g_InstrumentInfo` and uploads. `vs_audio_samplesLoad*` call into it; the transfer ritual (`SpuSetTransferStartAddr`/callback/`_isSpuTransfer`/`vs_sound_spuTransferring`) goes: the upload is a direct `pc_spu_upload(addr, data, size)`. The sound queue's code in main.c calls `pc_sound_bank_load` where it now calls `vs_audio_samplesLoadMusicBank` (a one-line change T9 must make or allow: see the interface). | about 250 lines (`25AC.c`, new `sound_bank.c`, `audio_libspu.c`), 1 day | A0 digests equal; SPU RAM digest equal after each bank (hash of the 512 KB after `_loadMenuSound` and after a room's music/effect banks, old build against new); `room_entry_sound_smoke`, `heal_audio_smoke`; lint counts fall |
| B2 | **Sample memory is a host object.** The 512 KB SPU RAM stays as the chip's own memory (the voice registers address it); a host-side bank table records each bank's address, size and file, so tools and the dev panel can show "what is loaded where" and a state carries a list instead of the chip's whole RAM only (the RAM stays in the state; the table is derived). Optional: bank load order independent of the RAM layout is not attempted (the driver's addresses are the game's). | about 150 lines, 0.5 day | state size equal; a dev-panel listing equals the loaders' log |
| B3 | **Decoded samples (only if it is exact).** Pre-decode a bank's ADPCM into 16-bit PCM at load so the chip stops decoding per voice per slice (CPU) and a later player-supplied replacement per instrument becomes possible. PS1 ADPCM carries filter state across blocks, and across a loop jump the hardware continues with the state at the loop end, not at the loop start, so a pre-decode is exact only where the loop point decodes the same; the first thing to measure is how many of the game's instruments differ (decode both ways, compare). Only the exact ones take this path unless the owner accepts a difference. | measure 0.5 day; build 1.5 days if it holds | per-instrument comparison table; A0 digests equal for the instruments taken; CPU of `pc_spu_render` before and after |
| B4 | **Instrument replacement by name.** `sample_replace`: a PCM wav with the bank's name and instrument index replaces the sample (loop points from the file's `smpl` chunk or the original's), when B3 holds. | about 200 lines, 1 day after B3 | no files: A0 equal; a file: the recorded voice equals the file resampled by the instrument's pitch |
| B5 | **Streams without the SPU double buffer.** The cutscene and effect streams (`Sound_Cutscene_*`) become host voices fed from the game's chunk list; the address IRQ and the half-buffer refills go (`SpuSetIRQ`, `audio_libspu.c`). The driver's commands (`0xE0..0xE6`) stay; the sequencing stays. | about 400 lines, 2 days | A0 digests equal for the cutscene span (an opening or an event with voice); no IRQ callbacks left; `sound_cutscene` smoke |

Order: A0–A2 (done), B1 (needs the T9 hook, below), B2, then B3 (measure) and B4/B5 by decision. A0 first since every later proof reads it. Total A (A0 to A2): about 1.5 days; B (B1 to B5): about 5 days.

## The interface needed from the T9 queue (written down, not done by this worker)

1. **One call after Loaded.** In `vs_main_processSoundQueue` the `Loaded` branch calls `vs_audio_samplesLoadMusicBank(vs_main_soundData.soundData, 0)` and later asks `vs_sound_spuTransferring()`; and `_loadMenuSound` calls `vs_audio_samplesLoadBank(buf, 1)` / `vs_audio_samplesLoadSoundEffectBank(buf, 0, 1)`
   after `vs_main_diskLoadAsset`. B1 keeps those function names (they stay in `25AC.c`, which is not the queue's), so **no change is needed in main.c for B1 as long as those names and signatures stay**; what T9 must not do is call the sample uploader's internals or
   keep a second path that sizes or splits a bank. Once the queue is `pc_module_load`/`vs_main_cdWait` calls, `vs_sound_spuTransferring()` must remain callable (it returns 0 after B1, always: transfers are immediate).
2. **Names.** `_soundAssets`/`_soundFileSizes`/`_soundFileMap`/`_musicAssets` are the catalog's tables once T9 moves them to data. B1 wants one lookup `pc_sound_asset_name(kind, id)` (so the bank module and the dev panel can print the file's name) and the catalog's size by asset; it reads them, it does not own them.
3. **A bytes-ready entry for replacements (A2/B4).** If the queue ever serves a file by name from the plugins' folder (design B), the sound loaders must receive the bytes through the same call, not a second path. Nothing is needed until A2/B4.
4. **Stream assets.** `pc_asset_stream_sector(asset, index, out)` stays (A1 and A2 read sectors only through it). If T9 changes the stream reader's signature, say so here first.
5. **No new waits.** A1/A2 must not add `VSync`/`vs_main_cdWait` waits; the XA start/stop words in `vs_main_streamXa` (`VSync(3)` before the music, the CD volume calls in order) stay as they are until the owner decides they are game timing.

## What does not change

- With no replacement selected, the intro and ending recordings stay byte-for-byte identical. The game keeps its driver state, sound lock rules and deterministic field-clocked recording without a device.
- The sequencing: the AKAO driver stays original code (Zig/C) and keeps writing the register page; the chip core stays the MIT software SPU.
- No game data in the repository: golden digests only; every proof reads the user's tree or image.

## Open questions for the owner

1. B3: if some instruments loop differently once pre-decoded, accept the tiny difference for the rest (a faster, replaceable path) or keep the live decode for them only?
2. A2/B4: plain PCM wav replacements are enough without a library; is a compressed format (Ogg/Opus needs a decoder) wanted at all?
3. The CD stage's reverb send: today the SPU applies the reverb to CD audio only when the driver's bit is set, and it stays. Drop the rule instead (cleaner, changes the sound)?

## Status

A0 done (2026-12-06). `audio_golden_smoke` records six field-clocked PCM spans on the
64-bit reference build at `6ae067ad0`: title cursor (600 vsyncs), New Game prologue
in zone 1 room 0 (600), the fight in zone 48 room 10 with an enemy spell (600),
field menu navigation (300), intro movie (900), and early ending XA (900).
The fight, menu and ending boot through the test card's first save. The complete
test took 5.27 seconds in each of two consecutive runs with identical digests.
The digests live in `pc/tests/audio_golden_smoke.py`.
A1 done (2026-12-06). With an audio device, each sound slice advances the ending's
XA sector clock by one quarter of a field under the sound lock. Startup uses
the existing CD silence lead-in. The saved stream keeps its asset, sector index,
fraction and decoder history. The field-clocked path keeps its original fraction
values, and the intro movie still supplies audio on its video sector clock.
The SPU RPC reports the active XA sector and the host-only count of missing CD
frames while ending XA is active and CD input is enabled.

All seven targeted suites passed, including the six A0 PCM spans and
`xa_clock_smoke`. The full stream check reproduced the reference picture
digests, intro audio `897b8a11f51e` and ending audio `0e064e9ea87c`.
Both WAVs matched byte-for-byte (intro 15,594,680 bytes, ending 46,298,376
bytes). The SDL dummy audio thread advanced 23 XA sectors with zero
underrun frames in each 300 ms pause, once at XA startup and once during
the credits. Game vsync stayed fixed in both pauses. With the same
diagnostic on the field-clocked parent (`d684078b6`), the first pause
stalled at sector 1 and counted 9,422 missing CD frames. In a repeat
that continued to the second pause, the parent stalled at sector 376
with no additional underruns because its accumulated CD queue covered
those 300 ms.

Address lint counts matched the baseline. Quick verification built Linux
and Windows and passed its null and OpenGL lanes. Vulkan passed 18 of 20
checks, including the XA clock test. The worktree's unconfigured CTest
returned `FAIL (8)` (no tests found), and `golden_frames` skipped on both
renderers because the reference frames were absent.

A2 done (2026-12-06). Put a 44.1 kHz stereo 16-bit PCM WAV in
`<user plugins>/<folder>/audio/ENDING.XA.wav` or
`<user plugins>/<folder>/audio/TITLE.STR.wav`. The root is `ROOD_PLUGINS`
or `pc/user/plugins`. Keep the asset basename and its extension, then append
`.wav`. The first match in sorted, non-hidden user folders wins, independently
of Lua plugin enablement. An unreadable or unsuitable WAV logs once per lookup
and falls back to XA. The settings file, settings RPC and Controls panel expose
`xa_replace` (default 1). The choice applies at stream start and state restore.

The original stream delivers the same sectors on the same clock. Each audio
sector takes the WAV frames at its original 44.1 kHz sample position. The CD
attenuation matrix, SPU CD volume, enable and reverb still apply. The WAV and
its working cursor are host-only. On restore the saved sector index recovers
that cursor by counting preceding audio spans, skipping movie picture sectors.
With a changed WAV, a new setting or a missing WAV at resume, the saved CD queue
plays its already buffered frames, and subsequent sectors use the replacement
choice made at restore. A short WAV supplies zero PCM through the rest of the
stream, and a long WAV ends with the original stream.

`xa_replace_smoke` matched all 160,123 generated source frames for each
stream at the expected recording offsets. The intro matched the CD and master
gain shifts exactly. For the ending, subtracting a muted-XA run removes the
room's reverb and allows one PCM count for rounding at the master volume
stage. After the WAV ends, output matches the muted run. Rewind and a new
process both reproduced 206,006 ending tail frames and 147,147 intro tail
frames byte for byte. The ending comparison outlasts the saved CD queue
while replacement PCM is still playing. The settings RPC disable case and a
22.05 kHz WAV both reproduced the original audio.

With no replacement, `stream_smoke --full` reproduced all picture digests
and the intro and ending audio digests `897b8a11f51e` and `0e064e9ea87c`.
Both WAVs matched the reference byte for byte (15,594,680 and 46,298,376
bytes respectively). All five targeted suites passed, including the six
`audio_golden_smoke` PCM spans, `ending_smoke`, `movie_resume_smoke` and
`xa_clock_smoke`. Address lint matched the baseline.

Quick verification built Linux and Windows. Null passed 2/2, OpenGL passed
4/5 and Vulkan passed 21/23 including `xa_replace_smoke`. Both hardware
renderers skipped `golden_frames` because the worktree had no reference
frames. The quick lane returned 1 because CTest found no configured tests
(`FAIL (8)`). Replacement playback was tested through field-clocked WAV
capture. The device-clock check used SDL dummy output, and Windows was
cross-built only.

B1 through B5 are pending.
