# T19 and T18a: native streamed audio and sound samples (plan, 2026-12-06)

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
- **Samples.** An AKAO bank contains a header, an instrument table (`FSoundInstrumentInfo`, with relative start and loop addresses, fine tune and ADSR)
  and the ADPCM payload. The queue loads bytes into the heap and calls the existing `vs_audio_samplesLoad*` entry points in `25AC.c`.
  `sound_bank.c` validates the header, selects the destination, relocates the instrument records and uploads the samples under the sound lock.
  `vs_main_processSoundQueue` still polls the slot via `vs_sound_spuTransferring` before it frees the buffer.
  File ids come from `_soundAssets`, `_soundFileSizes`, `_soundFileMap` and `_musicAssets` in `main.c`.
- **Streams in the SPU.** Cutscene sound and long effects (`vs_audio_controlStartCutsceneStream`, `Sound_Cutscene_*` in `25AC.c`) use two halves of SPU RAM.
  B5 refills those halves directly from game memory after the slice that decoded the crossing block.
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
| Bank upload status for the sound queue | `vs_sound_spuTransferring` | 0 on success, -1 on error |
| Bank placement in the driver’s SPU address space | `sound_bank.c` | same slot and address arithmetic |
| Stock samples are PS1 ADPCM, decoded per voice each slice. A plugin WAV can supply PCM for an individual instrument | `psycross-audio` core | B3 cache closed after measurement, B4 overrides available |
| Cutscene and effect stream voice programming and SPU RAM layout | `25AC.c`, `sound_stream.c` | voices and RAM layout stay (B5) |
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
| B1 | **Banks are named and parsed on the host.** `pc_sound_bank_load(kind, bytes, size, slot)` validates the AKAO header, chooses the existing music or effect destination, relocates `g_InstrumentInfo` and uploads directly to SPU RAM under the sound lock. Whole-file and chunked loads share the same host module. The existing `25AC.c` entry points keep their signatures, and the queue can poll `vs_sound_spuTransferring()` for success or error. | `sound_bank.c`, `25AC.c`, `audio_spu.cpp` | A0 PCM and four checkpoints of SPU RAM and instrument bytes match the parent. `spu_banks` exposes the digests and loaded ranges. |
| B2 | **Expose the host bank table.** The developer Controls panel and `spu_banks` show the same live bank and free-range view of the 512 KB SPU RAM. The table is reconstructed from the saved driver bindings, instrument table and SPU RAM using the asset catalog. | diagnostics and restore | equal snapshot sizes, loader-log and RPC agreement, and matching RPC output after a fresh-process restore |
| B3 | **Decoded samples (only if exact).** Pre-decode a bank's ADPCM into 16-bit PCM at load to reduce per-voice CPU cost and make player-supplied replacements possible. PS1 ADPCM carries filter history across blocks and loop jumps. Compare decode-once PCM against the live decoder before choosing which instruments qualify. The coordinator limited eligibility to bit-identical samples. Other instruments keep live decode. | measurement first, implementation by decision | per-instrument comparison table, plus A0 digests and before/after `pc_spu_render` timing for a future implementation |
| B4 | **Instrument replacement by name.** `sample_replace` selects a PCM WAV for a bank instrument when a plugin supplies one. The SPU voice consumes it at its existing pitch with the WAV or original loop bounds. | done | A0 digests and `sample_replace_smoke` |
| B5 | **Host-fed cutscene and effect streams.** The host owns the AKAO cursor and directly uploads alternating halves of SPU RAM. The game keeps its voices, register writes and commands (`0xE0..0xE6`). | done | Parent PCM parity for the Cure Root span, midstream resume and rewind, and the explicit stop command |

Order: A0–A2 (done), B1 (done through the existing loader entry points), B2, then B3 (measure) and B4/B5 by decision. A0 first since every later proof reads it. Total A (A0 to A2): about 1.5 days; B (B1 to B5): about 5 days.

## The interface needed from the T9 queue

1. **One call after Loaded.** In `vs_main_processSoundQueue` the `Loaded` branch calls `vs_audio_samplesLoadMusicBank(vs_main_soundData.soundData, 0)` and later asks `vs_sound_spuTransferring()`; and `_loadMenuSound` calls `vs_audio_samplesLoadBank(buf, 1)` / `vs_audio_samplesLoadSoundEffectBank(buf, 0, 1)`
   after `vs_main_diskLoadAsset`. B1 keeps those function names (they stay in `25AC.c`, which is not the queue's), so **no change is needed in main.c for B1 as long as those names and signatures stay**; what T9 must not do is call the sample uploader's internals or
   keep a second path that sizes or splits a bank. Once the queue is `pc_module_load`/`vs_main_cdWait` calls, `vs_sound_spuTransferring()` must remain callable (it returns 0 on completion or -1 on error after B1).
2. **Names.** `_soundAssets`/`_soundFileSizes`/`_soundFileMap`/`_musicAssets` are the catalog's tables once T9 moves them to data. B1 uses the decimal AKAO id and the existing asset catalog to resolve `SOUND/WAVE####.DAT` and look up its size. A future caller that has the bytes and their length can pass both to `pc_sound_bank_load`.
3. **A bytes-ready entry for replacements (A2/B4).** If the queue ever serves a file by name from the plugins' folder (design B), the sound loaders must receive the bytes through the same call, not a second path. Nothing is needed until A2/B4.
4. **Stream assets.** `pc_asset_stream_sector(asset, index, out)` stays (A1 and A2 read sectors only through it). If T9 changes the stream reader's signature, say so here first.
5. **No new waits.** A1/A2 must not add `VSync`/`vs_main_cdWait` waits; the XA start/stop words in `vs_main_streamXa` (`VSync(3)` before the music, the CD volume calls in order) stay as they are until the owner decides they are game timing.

## What does not change

- With no replacement selected, the intro and ending recordings stay byte-for-byte identical. The game keeps its driver state, sound lock rules and deterministic field-clocked recording without a device.
- The sequencing: the AKAO driver stays original code (Zig/C) and keeps writing the register page; the chip core stays the MIT software SPU.
- No game data in the repository: golden digests only; every proof reads the user's tree or image.

## Open questions for the owner

1. The CD stage's reverb send: today the SPU applies the reverb to CD audio only when the driver's bit is set, and it stays. Drop the rule instead (cleaner, changes the sound)?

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

B1 done (2026-12-06). `sound_bank.c` owns the AKAO header, slot selection,
instrument relocation and whole-bank and chunked uploads. The queue still
calls the original entry points. `vs_sound_spuTransferring()` reports 0 on
success and -1 on error. The `spu_banks` RPC reports FNV-1a 64 of all 512 KB
of SPU RAM and the 256 instruments. It also lists the bank kind, slot,
instrument range, SPU range, AKAO id and catalog asset id when known. The
list tracks uploads since the last SPU reset or state restore and lives
outside saved game state.

`sound_bank_smoke` uses the reference build at `2fd42c7f0` for title (960),
New Game in zone 1 room 0 (3300), a fight in zone 48 room 10 (1873) and the
active ending XA stream (1793). The saved SPU RAM and instrument bytes
match at all four vsyncs. The only differences in the serialized SPU are
the legacy transfer start address and cursor. Bank uploads leave those
fields alone. The cutscene and long-effect paths still use
the SPU address IRQ, transfer address, mode and synchronous completion
callbacks. Those paths are B5.

All nine targeted suites passed, including the six A0 PCM spans, the
four bank checkpoints, room-entry and heal audio, XA clock and replacement,
the ending, snapshots and engine rewind. Address lint fell by four unnamed
symbols and 21 unnamed fields.

Quick verification built Linux and Windows. Null passed 2/2, OpenGL
passed 4/5 and Vulkan passed 24/26 on the one-job-per-lane rerun.
`golden_frames` skipped on both hardware renderers because the worktree
had no reference frames. The worktree had no configured CTest tests
(`FAIL (8)`).

B2 done (2026-12-06). In the developer overlay, open **Graphics**, then
**Controls** and **SPU sample banks**. The panel and `spu_banks` show loaded bank types, byte
ranges, sizes, instrument ranges and catalog names. Range ends are exclusive.
Free ranges exclude the capture and cutscene buffer, the configured reverb area
and any bank upload in progress. Set `ROOD_SPU_BANK_LOG` to a file to record loader
events without adding them to the snapshot's replay log.

`sound_bank_smoke` matched the complete RPC list against the loader log at title,
opening, fight and ending checkpoints (3, 4, 5 and 4 banks), checked the free
ranges and reproduced the opening and fight tables in fresh-process restores.
With the 64-bit null renderer, the intro movie snapshot at vsync 1100 was
9,900,097 bytes on both `4c851c2be` and B2. The zone 1 room 0 snapshot at vsync
3300 was 9,911,079 bytes on both.

### B3 measurement (2026-12-06)

The measurement used `pc/tools/sample_decode_check.cpp` against the exact PsyCross
core and the generated asset catalog. It read every cataloged WAVE sample
bank, including WAVE0200 for effects. The catalog also contains 169 nonempty
MUSIC sequences and 78 nonempty SE sequence files (EFFECT and SEP). Those
files select or sequence sounds from the WAVE banks. It counted 18 one-byte
WAVE placeholders and 47 sequence placeholders.

For each instrument, the tool keys on a unity-pitch voice with zero history
and records the raw 16-bit samples through the first end block. A Loop Start
flag can replace the initial repeat register. It then compares eight live
repeats, carrying the core's history across every jump, against the matching
PCM subsection from the first pass. A matching whole pass also matches its
final two samples, so the carried filter state repeats for a fixed loop.
End+Mute samples contribute only their first pass. Instrument numbers in the
table use the bank header's instrument range before slot relocation.

| Outcome | Instruments |
|---|---:|
| Cataloged entries across 83 banks | 3,152 |
| Loops measured | 2,634 |
| Exact loops | 83 (3.15% of loops) |
| Loops with differences | 2,551 |
| Exact one-shots | 376 |
| Total exact | 459 (14.56% of all entries) |
| Unclassified | 142 |

Of the 83 exact loops, 79 started with filter 0 and four used a nonzero filter.
Among the unclassified entries, 85 start outside the uploaded payload and
57 reach its boundary without an end flag. Their playback may depend on
adjacent SPU RAM. The largest difference was 39,085 PCM counts in WAVE0089
instrument 71, whose first differing sample was 28,056 from key-on
(zero-based). The per-instrument reports agreed byte-for-byte with
`ROOD_ASSETS=files` and `ROOD_ASSETS=check`.

**Decision (coordinator, 2026-12-06): B3 is closed and will not be built.** 14.56 % of the entries (3.15 % of the loops) pre-decode bit-identically and the live decode is 1.5 % of the audio period, so a decode cache would change the sound for most instruments or help nothing. The checker (`pc/tools/sample_decode_check.cpp`) was culled after it served its purpose (it is in the history before the cull commit; it linked the catalog and the PsyCross core objects and decoded each instrument live and once for eight loop iterations).

For the CPU baseline, a scratch relink instrumented `pc_audio_slice` with
`CLOCK_THREAD_CPUTIME_ID` at slice entry and exit and immediately around
`pc_spu_render`. Three runs used the A0 fight route in zone 48 room 10 with
the 64-bit null renderer and field-clocked audio. Each run completed the
enemy spell and covered vsyncs 1873–2472 (2,400 slices). On the Intel Core Ultra
7 265K with affinity 11–13 and nice 15, the median of the three run averages was
0.06268 ms per slice in `pc_spu_render` and 0.06373 ms for the whole slice. Render took 98.36% of
slice CPU time and 1.50% of the 4.167 ms audio period. Render time includes
interpolation, envelopes, mixing and reverb alongside ADPCM decode.

The cadence cost and 3.15% exact-loop coverage make a pre-decode cache a low
priority for CPU savings on this host. A future implementation would need an
A0 comparison to prove the integration and before/after CPU timing to
quantify the benefit. It must also preserve runtime repeat-register writes,
ENDX and IRQ behavior. Keep live decode for differing and unclassified entries.

### B4 instrument WAVs (2026-12-06)

Put a 16-bit PCM WAV in `<plugins>/<name>/audio/samples/<BANK>/<N>.wav`.
Use the bank file's basename and extension, such as `WAVE0000.DAT` or
`WAVE0200.DAT`, and the decimal instrument number in the bank's header
before relocation. For example, the field menu cursor is
`audio/samples/WAVE0000.DAT/19.wav`. The same sorted user-plugin folder
lookup as XA applies, independently of Lua enablement. `ROOD_PLUGINS`
selects the root, which defaults to `pc/user/plugins`.

Mono supplies the source PCM directly. Stereo uses the left channel. Any
valid WAV rate is accepted. The SPU's pitch register determines the playback
rate and the original interpolation, ADSR, volume and reverb stages process
the samples. The first `smpl` loop supplies the bounds for a forward repeat.
Without a file loop, an original End+Repeat loop fits when the WAV reaches
its end block, counting 28 samples per block. End+Mute and absent or
out-of-range original loops play the WAV as a one-shot. A malformed or
unsupported WAV logs once per lookup and the voice plays its ADPCM source.

`sample_replace` defaults to 1 and is available in project settings, the
settings RPC and **Graphics → Controls**. It applies on bank load and
state restore. The **SPU sample banks** table and `spu_banks` list the
header instrument numbers with overrides. Voices with the same relocated
start address share the replacement for that address.

Replacement files and the address registry are host data. A save contains
voice playback position and a fingerprint. On resume, a matching WAV
continues at the saved sample. If the WAV is missing or has changed, the
voice reconstructs the original ADPCM decoder and interpolation history up
to the saved sample position, within SPU RAM bounds.

`sample_replace_smoke` uses the first pass of the live decoder for the
2,632-sample one-shot in `WAVE0200.DAT` instrument 162. A 32 kHz stereo WAV
with that PCM in its left channel reproduced all 441,441 frames of the
fight recording (MD5 `9756390ae61cec8fd4e23c783afd872f`). A square wave
changed 3,011 frames within the one-shot's playback window. A 53-sample
`smpl` loop matched expanded PCM and resumed exactly in a fresh process.
Restarting the changed one-shot with the same WAV reproduced 8,829 tail
frames. Missing and changed WAVs both reproduced the original ADPCM tail.
Invalid WAV and disabled-setting runs matched the stock PCM.

All 11 targeted suites passed, including all seven stock PCM golden
spans, nine snapshot-equivalence checkpoints and the byte-exact
600-frame split-host rewind. PS1 address lint matched the baseline in
every category.

Quick verification built Linux and Windows and passed 2 null, 35 Vulkan
and 4 OpenGL checks.
`golden_frames` skipped on both hardware renderers because the reference
frames were absent. CTest returned `FAIL (8)` with no configured tests.

B5 done (2026-12-06). `sound_stream.c` owns the AKAO cursor, loop target
and next half to refill. It uploads directly with `pc_spu_upload`. The core
reports a read covering the same byte the old address IRQ watched (half start
plus 8), including reads by keyed-off voices. `pc_audio_slice` syncs the registers,
advances XA, renders the full slice, then services the read. This preserves
when the refill and repeat register writes take effect and when the silent
block at the end keys the voices off. The feeder's cursor and next block
are in the generic saved statics, and the SPU state saves the buffer bytes
and voice decoding positions.

The real stream route starts from the save room (zone 9, room 17). L2 + Up
opens the original quick misc list. Using its Cure Root on Ashley loads
`EFFECT/E171.P`. The BATTLE effect package binds its embedded AKAO block as
slot 3, and the sound track's kind-2 key calls
`vs_audio_playCutsceneStreamSlotCentered` and dispatches driver command `0xE0`.
The field-clocked golden spans vsyncs 2230–2709. All 353,153 stereo
frames match the preserved `6502dcc26` build byte for byte, with PCM MD5
`406c15e933d46ce67f6f60cb26d27efb`.

`sound_stream_smoke` saves at vsync 2446, with 0x27c0 bytes per channel
still to upload. Rewind and a new-process resume match all 176,576 stereo
frames through subsequent refills and playback end (PCM MD5
`2715154b969a6f6fd9752b75cea0b544`). It also uses
the development RPC to issue `0xE2` while the stream voices are active,
checking that the key-off is effective between driver ticks and refills stop.
The Cure Root fixture covers a finite mono stream. Stereo streams, looping
streams and device-clocked cutscene playback have no PCM parity fixture.

All ten targeted suites passed on the final 64-bit Linux build, including
the seven PCM spans, sound banks, room entry, heal decay, XA clock and
replacement, ending, snapshot equivalence and engine rewind. The PS1
address lint counts stayed at their baseline. The Windows cross-build
passed. The changed-suite verification returned the worktree's expected
CTest failure (no tests registered) and skipped golden frames without
local references.
