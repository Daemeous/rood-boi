# Smooth always (2026-12-14)

The owner's decision: smoothness at the display's rate is how the port works. The interp_* settings and their stepped paths are gone
(30c218e24); the tunables stay. The present tests check against the game frame's own picture pinned to its tick (RPC graphics `pin_tick`),
not against a game with interpolation off. `interpolate` stays only for the memory lane of `present_steps.both_rates`.
(2026-12-31: it is no setting any more, and has no row or checkbox: RPC graphics `interpolate` and `ROOD_TEST_INTERPOLATE`, for tests.)

## The pinned picture

- An image at a game frame's tick is that frame's picture as the display showed it there: phase 0 of the vsync it arrived at (gpu_hw.c
  `hw_target`, composed as there: hw_target, the classic UI, the screen fade).
- An image after the tick, inside the frame's interval (at most 8 vsyncs, where the display blends toward the next frame:
  `pc_hw_pin_live`), shows the tick's whole picture again. vk_present.c `pinned_finish` copies the tick's window image when it is made.
  Every image is still composed in full, so what a present does besides its pixels is the same in both runs.
- Past the interval, no game frame is due (the manual over a still picture, a load). The game's picture is still there, and the modern
  menus' own step is the only clock: the image shows the menus at the step and phase the display's image used.
- Bursts on the 119.88 Hz display start on a game frame's tick (`to_tick`, RPC graphics `arrivals`). A "settled" pin (the frame at the
  end of its interval) was tried and differed as much as an unaligned start.
- The rules are written in fade_present_smoke.py's docstring and `to_tick`.

## Causes found and fixed

- The map's rewind leak: a restore now forgets the phase lists (draw_items.c `pc_frame_restored`). They are host scratch, but a restore
  brought back the items they were attached to, so the first frame after a rewind drew the other timeline's lists.
- Host scratch moved out of saved state: the GTE's last unrounded projection, `pc_gpu_command` and `pc_gpu_immediate`. A rewind also
  restores the camera stick's easing.
- The modern menus' clock (`uidraw::ui_time()`): the spinner, the map's ring and in-betweens, the workshop blink and the system pulse ran
  on wall clocks. They now use the menus' own steps.
- The menus' clock ran at 1/n speed with n display phases: a build's step leaves out the phases' time, but the phases' time was never
  added to the clock. `pc_ui_draw_frame_ex` now adds it.
- The menus stepped a field on every present, including an RPC's redraw. pin_tick's own redraw put the two runs a field apart. They now
  step by the game's vsyncs since the last build (dev_overlay.cpp), and a redraw steps nothing and draws no phases.
- door: the grade pass was decided from the header's fade, which is the vsync before. So the image after a fade's last frame ran the
  pass and the next image did not, a +1 level difference on 6678 px. The pass is now decided from the image's own fade (vk_present.c
  `apply_present_fade`, post `grade_own` and `meter_own`). The live target did not change between those images (hashed): the coordinator's
  "copy at the tick" premise was not the cause, but the whole-picture hold above covers it anyway.
- Damage numbers are drawn by the presenter at the UI text scale. A redrawn frame includes the composed image's overlay.

## Results (this branch, last run)

- fade_present: 395 PASS, 0 FAIL when run directly, in 1497 s. Under run.py it hits the suite's 1500 s timeout at the last scenes. The
  timeout is unchanged from main; the 119.88 Hz runs added two games a scene. It needs a ruling.
- Passing: map_present, menu_present, minimap_present, title_present, screen_fade, display_rate, damage_numbers, modern_present,
  text_present, gauge_present, actor_word_present, ui_hits_display_rate, classic_parity, interpolation_smoke.
- `pc/tools/verify.sh --changed main`: quick lane passed (287 s).
- Windows build (`--target windows --nrd off`): builds. The menus' clock variable was named `clock`, which is ambiguous with the C
  library's `clock()` under MinGW. It is now `menu_clock`.
