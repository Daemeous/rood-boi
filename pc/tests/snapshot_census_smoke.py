#!/usr/bin/env python3
"""The pointer census (T17-S1, S3): no raw pointer is left in a save state.

    python3 pc/tests/snapshot_census_smoke.py [--card pc/build/test-saves] [--only NAME,...] [--limit N]

At each test checkpoint (checkpoints.py), and again FRAMES vsyncs and a field menu open and close later,
RPC snapshot census lists the 4-aligned 8-byte words of the state, as a file would hold it after the link codecs,
whose value is an address in a saved region, the game stack or the game image (snapshot.c
pc_snapshot_census). Each is a pointer no codec encodes: a resume elsewhere would leave it pointing at the
old place. The words into the image and its statics count too: the image is linked position-independent
(T17-S3). The game boots to each checkpoint (no save state) with the heap, port arena and stack where the
system places them, as every boot does, so a pointer's value is nothing like the small numbers a pair of
32-bit fields can spell.
Then in a story scene (STORY, as build_compare and determinism_smoke play it: from the title, RPC cutscene). And
in one game in the casters' room, after each of the uses (USES: Lightning Bolt and Explosion after a Solid Shock,
Eureka, Mark Trap, then a Cure Root and a Break Art through the menus) has ended and FRAMES vsyncs more: what keeps
its last use while idle.
A free heap block's payload is saved as zero (it is not state: blocks are handed out zeroed), so it holds none.
Names come from the binary's layout table (snapshot_diff.Symbols). PASS when the count (moved and pinned) is 0 everywhere.
"""
import argparse
import collections
import os
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402
import snapshot_diff  # noqa: E402


def name(symbols, word, bias=0):
    if word["region"] == "heap" and "kind" in word:  # (a heap word: its block's kind, the word's offset in it, its site)
        site = f", made at {symbols.code_name(word['site'] - bias)}" if word.get("site") else ""
        return f"heap {word['kind']}+{word['in_block']:#x} (value {word['to_at']:#x}{site})"
    if word["region"] in ("heap", "port"):  # (heap objects have no names here: the region)
        return word["region"]
    return symbols.name(word["at"] - bias)


def target(symbols, word, bias=0):
    if word["to"] in ("heap", "port", "stack"):
        return word["to"]
    at = word["to_at"] - bias
    named = symbols.code_name(at) if word["to"] == "image" else symbols.name(at)
    return f"{word['to']} {re.sub(r'[+]0x[0-9a-f]+$', '', named)}"  # (the object pointed at)


def census(game, symbols, label, limit, results=None):
    """The census's lines and its count of raw words: those into the heap, port arena or stack (moved), and those into
    the image and its statics (pinned), which a resume of the image loaded elsewhere would leave pointing at the old
    place. Names by the binary's link addresses, where this process loaded it taken off (snapshot_diff.load_bias).
    The result is appended to `results`, if given."""
    result = game.call("snapshot", action="census", limit=limit)
    if results is not None:
        results.append(result)
    if "error" in result:
        return [f"{label}: {result['error']}"], 1
    listed = result["count"] - result["moved"]
    pinned_words = {"words": []}
    while len(pinned_words["words"]) < listed:  # (pages: a reply holds some hundreds)
        page = game.call("snapshot", action="census", skip=len(pinned_words["words"]), limit=listed, pinned=True)
        if "error" in page or not page["words"]:
            return [f"{label}: the census's pinned words did not list ({page.get('error', 'none')})"], 1
        pinned_words["words"] += page["words"]
    bias = snapshot_diff.load_bias(game, symbols)
    # (a word the layout table types as an integer only looks like an address: not counted, nor is a heap word its block's
    # type declares as numbers (the census counts those apart); nor, while the image is pinned, any heap word: the pinned
    # image sits low, where a heap's colours and packed fields land.)
    pinned_list = [w for w in pinned_words.get("words", [])
                   if (symbols.position_independent if w["region"] in ("heap", "port")
                       else not symbols.holds_integer(w["at"] - bias))]
    pinned = len(pinned_list)
    # The same of a static's words into what moves (the random numbers: an array of ints, two of which read as an address). Those past the limit
    # are not named and stay counted.
    moved_list = [w for w in result["words"] if w["region"] in ("heap", "port") or not symbols.holds_integer(w["at"] - bias)]
    numbers = len(result["words"]) - len(moved_list)
    moved = result["moved"] - numbers
    lines = [f"{label}: {moved} raw pointers into the heap, port arena or stack and {pinned} into the image "
             f"and its statics ({listed - pinned + numbers + result['numbers']} more that only look like addresses), resume kind {result['kind']}"]
    for kind, words in (("moved", moved_list), ("pinned", pinned_list)):
        shown = collections.Counter()
        for word in words:
            shown[f"{re.sub(r'\[\d+\]', '[]', name(symbols, word, bias))} -> {target(symbols, word, bias)}"] += 1  # (array elements together)
        lines += [f"    {kind}: {where}" + (f" (x{n})" if n > 1 else "") for where, n in shown.most_common(40)]
        if len(shown) > 40:
            lines.append(f"    {kind}: ... {len(shown) - 40} more")
    return lines, moved + pinned


# After the uses (USES): what keeps its last use while idle (the effects' renderer slots, packages and pool; a trap's mark; an
# item's or an art's leftovers) is in the state of a field wait long after. Each is started by the action driver (RPC action,
# from a Solid Shock on the enemy captured through the menus), played to its end and FRAMES vsyncs on, then the census.
LIGHTNING_BOLT, EXPLOSION, EUREKA, MARK_TRAP = 98, 106, 93, 241  # (vs_main_actions ids)
USES = (("Lightning Bolt", LIGHTNING_BOLT, None), ("Explosion", EXPLOSION, None), ("Eureka", EUREKA, None),
        ("Mark Trap", MARK_TRAP, 0))  # (Mark Trap is no menu's: an actor's own)


def uses(symbols, card, limit):
    """The census after each use (USES), then after a Cure Root and a Break Art through the menus, in one game from the
    casters' room (skip_charging_smoke's); its lines and count."""
    import tempfile
    import charge_skip_soak as soak
    import skip_charging_smoke as smoke
    lines, total = [], 0
    with tempfile.TemporaryDirectory(prefix="census-uses-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        saves = rood_rpc.save_copy(card, work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}
        room = work / "room.snap"
        g = checkpoints.launch_at("save_room", card=str(saves), fast=True, log=work / "boot.log", extra_env=env)
        try:
            g.call("room_goto", zone=smoke.ROOM[0], room=smoke.ROOM[1], enemies=True, scripts=False)
            for _ in range(80):
                g.run(20)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            g.run(smoke.APPROACH)
            g.call("snapshot", action="save", path=str(room))
        finally:
            g.close()
        r = soak.Soak("uses", room, saves, env, work, None, fast=True)
        g = r.g

        def settled(what):
            for _ in range(soak.WATCHDOG // 6):
                g.run(6)
                if r.mode_now()[0] == 1:
                    break
            else:
                raise AssertionError(f"{what}: the action did not end")
            g.run(checkpoints.FRAMES)

        def count(what):
            nonlocal total
            more, n = census(g, symbols, f"after {what} and {checkpoints.FRAMES} vsyncs", limit)
            lines.extend(more)
            total += n
            print("\n".join(more), flush=True)

        try:
            r.prepare()
            g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
            for name, size in soak.SCHOOLS:
                for spell in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{spell}].unlocked", 1)
            g.run(4)
            g.call("action", capture=True)  # (a cast through the menus leaves the state the driver replays)
            r.refill()
            r.spell_menu()
            r.act("capture")
            g.call("action", capture=False)
            settled("the captured cast")
            for what, action, actor in USES:
                r.refill()
                began = g.call("action")["started"]
                reply = g.call("action", id=action) if actor is None else g.call("action", id=action, actor=actor)
                assert reply["accepted"], f"{what}: refused ({reply.get('why')})"
                for _ in range(60):
                    g.run(2)
                    if g.call("action")["started"] > began:
                        break
                else:
                    raise AssertionError(f"{what}: did not start")
                settled(what)
                count(what)
            r.refill()
            r.item_menu()
            r.act("Cure Root")
            settled("a Cure Root")
            count("a Cure Root")
            art, _ = r.learn_art()
            r.refill()
            r.art_menu(art)
            r.act("Break Art")
            settled("a Break Art")
            count("a Break Art")
        finally:
            r.close()
    return lines, total


STORY = "evt-0001"  # (the opening's first scene: its music starts from the sequence the field loaded; its room's effect scripts run)
STEPS = 30  # of 10 vsyncs, as determinism_smoke steps it


def story(symbols, limit):
    """The census in a story scene as build_compare plays it (determinism_smoke's story run): from the title with no card, the
    scene started (RPC cutscene), sought to its first frame, then STEPS times 10 vsyncs on; its lines and count."""
    import tempfile
    import time
    lines, total = [], 0
    with tempfile.TemporaryDirectory(prefix="census-story-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        game = checkpoints.launch_at("title", card=str(work / "no-card.mcd"), fast=True, log=work / "story.log")
        try:
            game.call("cutscene", action="start", scene=STORY)
            deadline = time.monotonic() + 300
            while not (lambda s: s["on"] and not s["busy"])(game.call("cutscene")):
                assert time.monotonic() < deadline, f"{STORY}: the scene did not start"
                time.sleep(0.1)
            game.call("cutscene", action="pause")
            game.call("cutscene", action="seek", frame=game.call("cutscene")["first"])
            while game.call("cutscene")["busy"]:
                assert time.monotonic() < deadline, f"{STORY}: the seek did not end"
                time.sleep(0.1)
            for step in range(STEPS):
                game.run(10)
                if step % 5 == 4 or step == STEPS - 1:  # (a census every 50 vsyncs: a room's effect scripts start a few in)
                    more, n = census(game, symbols, f"{STORY} step {step}", limit)
                    lines += more
                    total += n
        finally:
            game.close()
    print("\n".join(lines), flush=True)
    return lines, total


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--only", default="", help="comma-separated checkpoint names (and `story`, `uses`: a story scene, after the actions)")
    parser.add_argument("--limit", type=int, default=400, help="words listed per census")
    args = parser.parse_args()
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # boot: a resumed state's stale words would hold the old addresses
    symbols = snapshot_diff.Symbols(rood_rpc.BINARY)
    names = [n for n in checkpoints.CHECKPOINTS if not args.only or n in args.only.split(",")]
    total = 0
    for checkpoint in names:
        needs_card = checkpoints.CHECKPOINTS[checkpoint][0]
        game = checkpoints.launch_at(checkpoint, card=args.card if needs_card else None, fast=True)
        try:
            game.call("graphics", interpolate=False)
            lines, count = census(game, symbols, f"{checkpoint} at the checkpoint", args.limit)
            game.run(checkpoints.FRAMES)
            checkpoints._menu_probe(game)
            more, later = census(game, symbols, f"{checkpoint} {checkpoints.FRAMES} vsyncs and a menu later", args.limit)
        finally:
            game.close()
        total += count + later
        print("\n".join(lines + more), flush=True)
    if not args.only or "story" in args.only.split(","):
        total += story(symbols, args.limit)[1]
    if not args.only or "uses" in args.only.split(","):
        total += uses(symbols, args.card, args.limit)[1]
    print("PASS" if not total else "FAIL", f"({total} raw pointers in {len(names)} checkpoints' states, a story scene and after the uses)")
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
