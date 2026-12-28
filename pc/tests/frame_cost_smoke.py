#!/usr/bin/env python3
"""The fixed cost of a frame stays off the game thread (pc/src/frame_cost.h,
ROOD_PERF=1 counters through RPC perf), and what it no longer does draws
the same pictures.

    python3 pc/tests/frame_cost_smoke.py [--card CARD] [--out DIR]

From a copy of the card inside card_fixtures.card_guard (skipped without
one), in the save room, unpaced:
  - standing (300 vsyncs): no read-back of the target; the emissive
    matching hashes almost nothing (unmatched textures are hashed again
    only when their VRAM changed, not every frame); loading.ppm is not
    written at all while standing (it used to be every 64th frame: a 10-40 ms hitch
    every two seconds, issue 28); no glyph field is made on the drawing
    thread meanwhile (ui_text's warm-up is the glyph worker's), and with a
    save state the field costs what it does in a game booted to the save
    room (at most 1.25 x + 0.5 ms; the warm-up on the frame cost a resumed
    game 3-15 ms a vsync for its first seconds);
  - battle mode, the targeting sphere held: rows of the picture it samples
    are captures of the target (no copy, no read-back) (each read-back
    waited for the GPU's whole frame: the sphere and the menus dropped to
    12-20 fps with path tracing on);
  - the original Status screen (it redraws rows of its own picture): no
    read-back either."""
import argparse
import os
import pathlib
import sys


ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from card_fixtures import card_guard, default_save  # noqa: E402

failures = []


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def measure(game, vsyncs):
    game.call("perf", reset=True)
    game.run(vsyncs)
    perf = game.call("perf", reset=True)
    return perf.get("cpu_counts"), perf.get("cpu_sections", {})


def field_window(game):
    """Standing (300 vsyncs): the counters, and the glyph fields made on the drawing thread meanwhile (RPC ui_text
    fields_render): no new text is drawn there, so any is ui_text's warm-up done on the frame instead of the glyph worker."""
    before = game.call("ui_text").get("fields_render", 0)
    window = measure(game, 300)
    return window, game.call("ui_text").get("fields_render", 0) - before


def booted_field(card, out, extra):
    """The same standing field in a game booted to the checkpoint (no save state), its counters and drawn fields."""
    env = {"ROOD_PERF": "1", "ROOD_GI": "0", "ROOD_LIGHTS": str(out / "lights-booted"), "ROOD_WINDOW": "960x720", **extra}
    was = os.environ.get("ROOD_TEST_SNAPSHOTS")
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    try:
        game = launch_at("save_room", card=str(card), fast=True, log=out / "booted.log", extra_env=env)
    finally:
        if was is None:
            os.environ.pop("ROOD_TEST_SNAPSHOTS")
        else:
            os.environ["ROOD_TEST_SNAPSHOTS"] = was
    try:
        game.run(30)
        game.call("graphics", interpolate=False)
        return field_window(game)
    finally:
        game.close()


def moment_both(game, result, name, vsyncs):
    """A moment's counters with the live frame (interpolation off), then with interpolated frames (what players see)."""
    result[name] = measure(game, vsyncs)
    game.call("graphics", interpolate=True)
    game.run(10)
    result[name + " interpolated"] = measure(game, vsyncs)
    game.call("graphics", interpolate=False)
    game.run(10)


def play(card, out, name, extra):
    """The three moments in one game: their counters."""
    env = {"ROOD_PERF": "1", "ROOD_GI": "0", "ROOD_LIGHTS": str(out / f"lights-{name}"), "ROOD_WINDOW": "960x720",
           **extra}
    game = launch_at("save_room", card=str(card), fast=True, log=out / f"{name}.log", extra_env=env)
    result = {}
    try:
        game.run(30)
        game.call("graphics", interpolate=False)  # (the live frame's counters; the replays' follow: moment_both)
        result["field"], result["field_fields"] = field_window(game)
        result["resumed"] = game.checkpoint_resumed
        game.call("perf", reset=True)
        game.run(60)
        result["field_perf"] = game.call("perf", reset=True)  # (the Vulkan presenter's own sections, below)
        game.press("circle", vsyncs=3, settle=60)  # the weapon drawn
        game.call("input", buttons=["circle"], vsyncs=3)
        game.run(40)  # the targeting sphere open
        moment_both(game, result, "sphere", 60)
        for _ in range(3):
            game.press("cross", vsyncs=3, settle=40)
        game.run(60)
        for button, settle in (("triangle", 90), ("down", 20), ("down", 20), ("circle", 150)):
            game.press(button, vsyncs=4, settle=settle)
        moment_both(game, result, "status", 60)
    finally:
        game.close()
    return result


def run(args, out, card):
    new = play(card, out, "new", {"ROOD_PERF_STALL_MS": "0.001"})
    counts, sections = new["field"]
    if not check(counts is not None, "RPC perf reports the game thread's counters (cpu_counts)"):
        return 1
    print(f"      field: {sections.get('vsync', 0):.3f} ms a vsync; {counts}")
    # ui_text's glyph fields are made ahead of use on the glyph worker (glyph_worker.h), not on the frame: right after the
    # checkpoint (a resumed game has made none yet) the drawing thread makes none while nothing new is drawn, and the field
    # costs what it does in a game booted there (which made them during the boot).
    check(new["field_fields"] == 0, f"standing after the checkpoint: no glyph field made on the drawing thread "
          f"({new['field_fields']} made)")
    if new["resumed"]:
        (_, booted), booted_fields = booted_field(card, out, {"ROOD_PERF_STALL_MS": "0.001"})
        resumed = sections.get("vsync", 0)
        print(f"      field booted: {booted.get('vsync', 0):.3f} ms a vsync (resumed {resumed:.3f})")
        check(booted_fields == 0, f"booted: no glyph field made on the drawing thread while standing ({booted_fields} made)")
        check(resumed <= booted.get("vsync", 0) * 1.25 + 0.5,
              f"the field right after a resumed checkpoint costs what a booted one does ({resumed:.2f} vs "
              f"{booted.get('vsync', 0):.2f} ms a vsync; at most 1.25 x + 0.5)")
    else:
        print("      (booted at the checkpoint: no save state to compare with)")
    check(counts["readbacks"] == 0, f"standing: no read-back ({counts['readbacks']} a vsync)")
    check(counts["hashed_texels"] < 2000,
          f"standing: emissive matching hashes {counts['hashed_texels']:.0f} texels a vsync (< 2000)")
    check(counts["debug_ppm"] == 0, f"standing: loading.ppm written {counts['debug_ppm']:.2f} times a vsync (none: each write is a 10-40 ms hitch)")
    # The present path's sections (#28 diagnostics): one call each on the CPU, the presenter's passes on the GPU.
    perf = new["field_perf"]
    cpu = perf.get("cpu_sections", {})
    missing = [n for n in ("acquire", "submit", "queue_present", "gpu_alloc", "pipeline", "idle", "pool_reset", "swapchain", "overlay")
               if n not in cpu]
    check(not missing, f"cpu_sections name the present path's calls (missing: {missing})")
    gpu = perf.get("sections", {})
    if gpu:  # (Vulkan with timestamps)
        absent = [n for n in ("present", "text", "overlay") if n not in gpu]
        check(not absent, f"GPU sections split the presenter's passes (missing: {absent}; has {sorted(gpu)})")
    # A long image names where it went (frame_cost.h pc_cost_marks_*): every image counts as long here.
    log = (out / "new.log").read_text(errors="replace")
    images = [line for line in log.splitlines() if line.startswith("[perf] present image ")]
    check(images, "the log names where an image went ([perf] present image N ms: part ms, ...)")
    parts = {part.split()[0] for line in images for part in line.partition(":")[2].split(",") if part.strip()}
    known = {"sync_swapchain", "window_image", "lit_pass_record", "post_chain_record", "text_overlay", "overlay_record", "capture",
             "acquire", "blit_record", "frame_submit", "submit", "slot_wait_and_pool_reset", "queue_present", "present_done",
             "end_frame_timestamps", "timestamp_readback", "frame_done_callbacks", "pipeline_cache_save", "gi_update", "hw_set_display", "hw_target", "gi_room", "gi_movers", "gi_tex_refresh", "gi_tlas", "gi_lights", "gi_surface", "gi_run", "probes_update",
             "fogvol_update", "particles_update", "post_setup", "ubo_and_lights", "medium_texture", "photo_capture",
             "material_graph_poll", "shader_reload_poll"}
    check(parts and parts <= known | {"after"}, f"its parts are the presenter's named steps (unknown: {sorted(parts - known - {'after'})})")
    for scene in ("sphere", "status", "sphere interpolated", "status interpolated"):
        counts, sections = new[scene]
        print(f"      {scene}: {sections.get('vsync', 0):.3f} ms a vsync; {counts}")
        check(counts["readbacks"] == 0 and counts["gpu_copies"] == 0,
              f"{scene}: the rows of its own picture it samples are captures, not copies ({counts['gpu_copies']:.1f} copies a vsync), "
              f"no read-back ({counts['readbacks']:.1f})")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="where the game's logs and lights go")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "frame_cost"
    out.mkdir(parents=True, exist_ok=True)
    os.environ.pop("ROOD_SETTINGS", None)  # the defaults, not the user's settings
    with card_guard(out / "cards", source=args.card) as cards:
        status = run(args, out, cards.card1)
    print("PASS" if not status else f"FAIL ({len(failures)})")
    return status


if __name__ == "__main__":
    sys.exit(main())
