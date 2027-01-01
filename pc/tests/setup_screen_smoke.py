#!/usr/bin/env python3
"""The first-run setup screen (pc/src/ui/ui_setup.cpp) from an empty data root to the title.

    python3 pc/tests/setup_screen_smoke.py [--shots FOLDER] [--window WxH]

No game files: the screen opens instead of the game, refuses an image that is not the disc with a sentence, unpacks the right one (stopped once and
gone on with), applies the chosen set and the game starts from the tree. The sets' values are read from pc/assets/ui/setup.json, never written
here: they are the owner's. The pad, the keys and the pointer each reach what they show. Pictures of every step at interface sizes 100
and 150 are kept in the output folder."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import time

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT, Deadline, Game, RpcError  # noqa: E402

IMAGE = pathlib.Path(os.environ.get("ROOD_DISC") or ROOT / "disks/SLUS-01040.bin").absolute()
DATA = json.loads((ROOT / "pc/assets/ui/setup.json").read_text())
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def same(a, b):
    try:
        return a == b or abs(float(a) - float(b)) < 1e-4
    except ValueError:
        return False


class Screen:
    def __init__(self, game):
        self.game = game

    def __call__(self, action="state", **params):
        return self.game.call("setup", action=action, **params)

    def wait(self, what, timeout=120):
        """The state once `what(state)` holds."""
        deadline = Deadline(timeout)
        while True:
            state = self()
            if what(state):
                return state
            if deadline.passed():
                raise SystemExit(f"FAIL: the setup did not get there: {state['step']} {state['running']} {state['message']}")
            time.sleep(0.01)

    def refused(self, action, **params):
        try:
            self(action, **params)
        except RpcError as e:
            return str(e)
        return ""

    def setting(self, key):
        line = self.game.call("settings", get=key)
        text = line if isinstance(line, str) else line.get("line") or line.get("value") or ""
        return text.strip().removeprefix(key).strip()

    def values(self):
        return {key: self.setting(key) for key in DATA["sets"]["original"]}


def expected(name, detected):
    return {k: detected[k] if v == "detect" else v for k, v in DATA["sets"][name].items()}


def differ(got, want):
    return {k: (got[k], want[k]) for k in want if not same(got[k], want[k])}


def options(state, what="value"):
    """Each option of the Custom pages as the screen has it: its value, or what the player reads (shown)."""
    return {o["key"]: o[what] for p in state["pages"] for o in p["options"]}


def settings_file(path):
    return dict(line.split(" ", 1) for line in path.read_text().splitlines() if " " in line and line[0] != "#")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--shots", type=pathlib.Path)
    parser.add_argument("--window", default="960x720")
    args = parser.parse_args()
    if not IMAGE.exists():
        print("SKIP: no disc image")
        return 77
    for name in ("ROOD_ASSETS", "ROOD_DISC", "ROOD_DATA_ROOT", "ROOD_SETUP"):
        os.environ.pop(name, None)
    out = OUT / "setup_screen"
    shutil.rmtree(out, ignore_errors=True)
    shots = args.shots or out
    root = out / "game é"
    root.mkdir(parents=True)
    shots.mkdir(parents=True, exist_ok=True)
    tree = root / "data"
    disc = out / "my disc é.bin"
    disc.symlink_to(IMAGE)
    iso = out / "small.iso"
    with open(IMAGE, "rb") as f, open(iso, "wb") as o:
        for sector in range(200):
            f.seek(sector * 2352 + 24)
            o.write(f.read(2048))
    fresh = 0

    def launch(name, settings=None, **env):
        nonlocal fresh
        fresh += 1
        settings = settings or out / f"{name}.cfg"
        game = Game.launch(fast=True, log=out / f"{name}.log", extra_env={
            "ROOD_WINDOW": args.window, "ROOD_SETUP": "1", "ROOD_DATA_ROOT": str(root), "ROOD_SETTINGS": str(settings),
            "ROOD_DISC": str(out / "missing.bin"), "ROOD_BUTTON_PROMPTS": "", **env})
        screen = Screen(game)
        screen.wait(lambda s: s["active"])  # (the socket opens before the game's thread gets there)
        return game, screen, settings

    def shoot(screen, name):
        for scale in (100, 150):
            screen.game.call("settings", apply=[f"ui_scale {scale}"])
            screen.game.call("ui_menu", pointer={"x": -1, "y": -1})
            screen.game.wait_presents(30)
            screen.game.present_screenshot(shots / f"{name}-{scale}.png")
        screen.game.call("settings", apply=["ui_scale 100"])

    # ---- step 1: the image ----
    game, screen, settings = launch("first")
    screen.wait(lambda s: not s["running"])
    screen("image", path="")  # (a checkout with its image in disks/ has that one filled in)
    state = screen()
    check(state["step"] == "disc" and not state["image"] and not state["can_next"], "no game files: the screen; without an image, no NEXT")
    shoot(screen, "1-disc-empty")
    ground = json.loads((ROOT / "pc/assets/ui/theme.json").read_text())["colors"]["ground"]
    ground = tuple(int(ground[i:i + 2], 16) for i in (1, 3, 5))
    check(not settings.exists() or "ui_scale" not in settings_file(settings), "a new player: no settings file, or one with nothing of its own")
    for scale in (100, 150):
        with Image.open(shots / f"1-disc-empty-{scale}.png") as picture:
            corner = picture.convert("RGB").getpixel((4, 4))
        check(all(abs(a - b) <= 2 for a, b in zip(corner, ground)), f"in the theme's own colours at {scale} % ({corner}, the theme's {ground})")
    for path, result in ((out / "nothing.bin", "NO_FILE"), (iso, "ISO"), (ROOT / "README.md", "NOT_RAW")):
        screen("image", path=str(path))
        state = screen.wait(lambda s: not s["running"])
        check(state["result"] == result and state["message"] and state["step"] == "disc" and not state["can_next"], f"{result}: {state['message']}")
    check(screen.refused("next") and state["focus"] == "choose", "NEXT is refused without a right image, and the focus is on the chooser")
    shoot(screen, "1-disc-refused")
    pointer = args.window == "960x720"  # (where the places below are right)
    if pointer:
        game.call("ui_menu", pointer={"x": 500, "y": 204, "click": True})
        game.wait_presents(20)
        for keys in ({"keys": ["backspace"] * 9}, {"text": "né"}, {"keys": ["enter"]}):
            game.call("editor_input", focus="none", **keys)
            game.wait_presents(4)
        state = screen.wait(lambda s: not s["running"])
        check(state["image"] == str(ROOT / "né") and state["result"] == "NO_FILE", f"a click on the field, keys, text and Enter: that path ({state['image']})")
    screen("image", path=f'"{disc}"')  # (as pasted from a file manager)
    state = screen.wait(lambda s: not s["running"])
    check(state["result"] == "OK" and [c["ok"] for c in state["checks"]] == [True] * 3 and state["image"] == str(disc),
          "the disc's image: three checks, its path unmangled")
    shoot(screen, "1-disc-right")

    # ---- step 2: stopped, then gone on with ----
    screen("next")
    screen.wait(lambda s: s["progress"]["done"] > 20e6 or not s["running"])
    if args.shots:  # (the proof's pictures: while it writes)
        game.present_screenshot(shots / "2-unpack-midway-100.png")
    screen("cancel")
    state = screen.wait(lambda s: not s["running"])
    check(state["step"] == "disc" and state["can_next"] and not (tree / ".unpacked").exists(), "CANCEL: back at the image, no marker")
    check(settings_file(settings).get("setup_image") == str(disc), "the image's path is kept")
    before = screen.values()  # (nothing was ever chosen: the program's own)
    game.close()

    # Another start: the kept image is filled in; the pad alone goes through.
    game, screen, _ = launch("again", settings)
    state = screen.wait(lambda s: not s["running"])
    check(state["step"] == "disc" and state["image"] == str(disc) and state["can_next"], "the next start: that image filled in and checked")
    check(state["focus"] == "next", "the focus is on NEXT")
    game.call("input", buttons=["circle"], vsyncs=3)
    state = screen.wait(lambda s: s["step"] == "unpack")
    first = screen.wait(lambda s: s["progress"]["done"] or not s["running"])
    state = screen.wait(lambda s: not s["running"])
    check(state["result"] == "OK" and state["unpacked"] and (tree / ".unpacked").exists() and first["progress"]["total"],
          "Circle on NEXT: unpacked and marked")
    shoot(screen, "2-unpack-done")

    # ---- step 3 ----
    check(screen.values() == before, "the settings are still the program's own")
    screen("next")
    state = screen()
    check(state["step"] == "display" and state["choice"] == DATA["preselected"], f"{state['choice']} is chosen with nothing pressed")
    detected = state["detected"]
    shoot(screen, "3-display-enhanced")
    screen("look", choice="original")
    if pointer:
        game.call("ui_menu", pointer={"x": 595, "y": 154, "click": True})
        screen.wait(lambda s: s["choice"] == "enhanced", 20)
        check(True, "a click on Enhanced chooses it")
    check(screen.values() == before, "looking at Original and Enhanced changes nothing")
    kept = settings.read_bytes()
    names = {}  # what Custom's pages read while they show a set that is not written yet

    def custom_shows(name, message):
        state = screen("look", choice="custom")
        names[name] = options(state, "shown")
        want = {k: v for k, v in expected(name, detected).items() if k in names[name]}
        wrong = differ(options(state), want)
        check(not wrong and screen.values() == before and settings.read_bytes() == kept, f"{message}, and nothing is written {wrong or ''}")
    custom_shows("enhanced", "Custom after Enhanced begins from Enhanced")
    for page in DATA["custom"]:
        screen("page", id=page["id"])
        shoot(screen, f"3-display-custom-{page['id']}")
    screen("look", choice="original")
    shoot(screen, "3-display-original")
    custom_shows("original", "and after Original from Original")
    first_key = DATA["custom"][1]["options"][0]["key"]
    check(screen.refused("option", key=first_key, value="wrong") and screen.values() == before and settings.read_bytes() == kept,
          "a value an option does not have is refused, and the set it stood on is not written")
    now = options(screen())[first_key]
    flip = "0" if now == "1" else "1"
    screen("option", key=first_key, value=flip)
    want = {**expected("original", detected), first_key: flip}
    check(not differ(screen.values(), want), f"the first option changed: Original and that option {differ(screen.values(), want) or ''}")
    screen("look", choice="original")
    screen("apply")
    check(options(screen(), "shown") == names["original"], "Original's options read as they did before it was written")
    first = screen.values()
    check(not differ(first, expected("original", detected)), f"Original, as the file has it {differ(first, expected('original', detected)) or ''}")
    check(screen()["look"] == "original", "and the settings are recognised as Original")
    screen("look", choice="enhanced")
    screen("apply")
    got = screen.values()
    check(not differ(got, expected("enhanced", detected)), f"Enhanced, as the file has it {differ(got, expected('enhanced', detected)) or ''}")
    check(screen()["look"] == "enhanced", "and recognised as Enhanced")
    wrong = {k: (names["enhanced"][k], v) for k, v in options(screen(), "shown").items() if names["enhanced"][k] != v}
    check(not wrong, f"Enhanced's options read as they did before it was written {wrong or ''}")
    check(screen.refused("option", key="ui_menus", value="1"), "an option outside Custom is refused")
    screen("look", choice="original")
    screen("apply")
    check(screen.values() == first, "Original again: the same values as the first time")

    screen("look", choice="custom")
    lines = settings_file(settings)
    flip = "0" if screen.setting("ui_menus") == "1" else "1"
    screen("option", key="ui_menus", value=flip)
    now = settings_file(settings)
    changed = {k for k in {*lines, *now} if lines.get(k) != now.get(k)}
    check(screen.setting("ui_menus") == flip and changed <= {"ui_menus"}, f"Custom: one option writes its own key only ({changed})")
    check(screen()["look"] == "custom", "which is neither set now")
    for key, value, what in (("no_such_key", "1", "an unknown key"), ("ui_wire_width", "2", "a key no page has"), ("aa", "wrong", "a value it does not have")):
        check(screen.refused("option", key=key, value=value), f"{what} is refused")
    pages = screen()["pages"]
    check([p["id"] for p in pages] == [p["id"] for p in DATA["custom"]] and all(o["label"] and o["shown"] and (o["enabled"] or o["reason"])
          for p in pages for o in p["options"]), "every option of every page has a name, a value and, when it cannot run, why")

    # the pad: down from the choices past the window's rows to PLAY, and back up
    screen("look", choice=DATA["preselected"])
    screen("display", fullscreen=False, width=1280, height=720)
    state = screen.wait(lambda s: (s["window"]["width"], s["window"]["height"]) == (1280, 720), 20)
    check(True, "the window takes the size asked for")
    seen = [state["focus"]]
    for button in ["down"] * 3 + ["up"] * 3:
        game.call("input", buttons=[button], vsyncs=3)
        deadline = Deadline(3)
        while screen()["focus"] == seen[-1] and not deadline.passed():
            time.sleep(0.01)
        seen.append(screen()["focus"])
        time.sleep(0.05)
    check(seen[1:4] == ["window", "size", "next"] and seen[4:6] == ["size", "window"] and seen[6].startswith("look."),
          f"the pad's Down and Up walk the screen ({seen})")

    # a small window at 150 %: everything is reached with the pad, and what has the focus is whole in the page's window
    def press(button):
        before = screen()["focus"]
        game.call("input", buttons=[button], vsyncs=3)
        deadline = Deadline(3)
        while screen()["focus"] == before and not deadline.passed():
            time.sleep(0.01)
        deadline = Deadline(5)
        while not deadline.passed():  # (the page glides there)
            game.wait_presents(2)
            page = game.call("ui_menu")["layout"]["page"]
            if abs(page[0] - page[1]) < 0.01:
                break
        return screen()["focus"], page
    screen("display", fullscreen=False, width=1280, height=800)
    screen.wait(lambda s: (s["window"]["width"], s["window"]["height"]) == (1280, 800), 20)
    game.call("settings", apply=["ui_scale 150"])
    for page in DATA["custom"]:
        screen("look", choice="custom")
        screen("page", id=page["id"])
        game.wait_presents(10)
        want = [f"option.{o['key']}" for o in page["options"]] + ["window", "size"]
        for button, end in (("down", "next"), ("up", "look.")):
            seen, cut = [], []
            for _ in range(len(want) + 4):
                focus, (scroll, _, y0, y1, top, bottom) = press(button)
                if focus.startswith(end):
                    break
                seen.append(focus)
                if focus in want and not (y1 > y0 and y0 - scroll >= top - 0.5 and y1 - scroll <= bottom + 0.5):
                    cut.append((focus, y0 - scroll, y1 - scroll, top, bottom))
            check(focus.startswith(end) and set(want) <= set(seen) and not cut, f"{page['id']}, {button}: every row reached and whole ({cut or len(seen)})")
        layout = game.call("ui_menu")["layout"]
        check(layout["scale"] == 1.5 and not layout["overlaps"] and not layout["offscreen"], f"{page['id']}: at 150 %, no text over another or outside ({layout['first_overlap']}{layout['first_offscreen']})")
    game.call("settings", apply=["ui_scale 100"])

    # Cross confirms: its sentence, the footer's icons and the buttons follow at once
    def cross_row():
        return next(o["help"] for p in screen()["pages"] for o in p["options"] if o["key"] == "qol_confirm_cross")

    def footer(name):
        game.wait_presents(20)
        game.present_screenshot(shots / f"{name}.png")
        with Image.open(shots / f"{name}.png") as picture:
            return picture.convert("RGB").crop((160, 735, 320, 785)).tobytes()
    screen("option", key="qol_confirm_cross", value="1")  # (a change writes the set Custom stands on: before the icons are fixed)
    game.call("settings", apply=["button_prompts original"])
    screen("option", key="qol_confirm_cross", value="0")
    off, circle = cross_row(), footer("5-circle-confirms")
    screen("option", key="qol_confirm_cross", value="1")
    on, cross = cross_row(), footer("5-cross-confirms")
    check(off != on and off.startswith("Circle confirms") and on.startswith("Cross confirms"), f"Cross confirms: a sentence for each ({off} {on})")
    check(circle != cross, "the footer's icons follow it at once")
    screen("look", choice="custom")
    press("down")
    game.call("input", buttons=["circle"], vsyncs=3)
    state = screen.wait(lambda s: s["step"] != "display", 10)
    check(state["step"] == "unpack", "and Circle goes back")
    screen("next")
    screen("option", key="qol_confirm_cross", value="0")
    check(footer("5-circle-again") == circle, "off again: the icons as they were")
    screen("look", choice=DATA["preselected"])
    screen("display", fullscreen=False, width=1280, height=720)
    screen.wait(lambda s: (s["window"]["width"], s["window"]["height"]) == (1280, 720), 20)

    screen("finish")
    check(not screen()["active"], "PLAY closes the screen")
    game.wait_title()
    check(True, "and the game reaches the title")

    # ---- Options > Display > Setup, over the running game ----
    def vsync():
        return game.status()["vsync"]
    at = vsync()
    state = screen("open")
    check(state["mode"] == "from_options" and state["step"] == "disc" and state["files"] > 5000 and state["can_next"], "from Options: the files are there")
    shoot(screen, "4-options")
    screen("check_again")
    state = screen.wait(lambda s: not s["running"])
    check(state["result"] == "OK" and state["unpacked"], "Check again: every file is right")
    bad = tree / "MENU/MENU0.PRG"
    right = bad.read_bytes()
    bad.write_bytes(right[:100] + bytes([right[100] ^ 1]) + right[101:])
    screen("check_again")
    state = screen.wait(lambda s: not s["running"] and s["repair"] and s["checks"])
    check("MENU/MENU0.PRG" in state["repair"] and not state["unpacked"] and not (tree / ".unpacked").exists(), f"a changed file: {state['repair']}")
    check(state["image"] == str(disc) and state["can_next"], "the image it came from is offered")
    shoot(screen, "4-options-repair")
    screen("next")
    state = screen.wait(lambda s: not s["running"])
    check(state["result"] == "OK" and bad.read_bytes() == right and (tree / ".unpacked").exists(), "unpacked again: right")
    screen("next")
    check(screen()["choice"] == screen()["look"], "the choice shown is the set the settings match")
    values = screen.values()
    screen("finish")
    check(not screen()["active"] and screen.values() == values, "Done closes it and changes nothing")
    screen("open")
    screen("back")
    check(not screen()["active"] and vsync() == at, "Back closes it, and the game stood where it was")

    # Looking around from Options writes nothing: the whole file is compared. First with a set's settings, then with the player's own.
    def to_look():
        state = screen("open")
        return screen("next") if state["step"] == "disc" else state

    def leave(way):
        if way == "Esc":
            game.call("editor_input", focus="none", keys=["escape"])
            screen.wait(lambda s: s["step"] == "disc", 10)
            game.call("editor_input", focus="none", keys=["escape"])
        elif way == "Close":
            # (by the pointer: the game stands still, so the pad's RPC press would never be let go)
            window = screen()["window"]
            scale = game.call("ui_menu")["layout"]["scale"]
            look = DATA["layout"]
            game.call("ui_menu", pointer={"x": int((look["margin_x"] + 20) * scale), "y": int(window["height"] - look["foot_h"] * 0.5 * scale), "click": True})
        else:
            screen("back")
            screen("back")
        screen.wait(lambda s: not s["active"], 10)

    def looked_around(whose):
        kept, values = settings.read_bytes(), screen.values()
        for way in ("Back", "Close", "Esc"):
            for choice in ("original", "enhanced"):
                to_look()
                screen("look", choice=choice)
                leave(way)
                check(screen.values() == values and settings.read_bytes() == kept, f"{whose}: {way} after choosing {choice} applies nothing")
        return kept, values
    now = screen()["look"]
    other = "original" if now != "original" else "enhanced"
    kept, values = looked_around("a set's settings")
    to_look()
    screen("look", choice=other)
    state = screen("look", choice="custom")
    want = {k: v for k, v in expected(other, detected).items() if k in options(state)}
    check(not differ(options(state), want) and settings.read_bytes() == kept, f"Custom after {other} shows {other}, unwritten")
    leave("Back")
    check(screen.values() == values and settings.read_bytes() == kept, "and Back from there applies nothing")

    flip = "0" if screen.setting("ui_menus") == "1" else "1"
    game.call("settings", apply=[f"ui_menus {flip}", "haze off", "dust 0.3", "button_prompts xbox"])
    game.call("settings", action="save")
    kept, values = looked_around("the player's own settings")
    state = to_look()
    card = next(c for c in DATA["choices"] if c["id"] == "custom")
    check(state["choice"] == "custom" and state.get("text") == card.get("text_own"), f"the player's own settings: Custom, with its own sentence ({state.get('text')})")
    own, shown = options(state), options(state, "shown")
    for choice in ("enhanced", "original"):
        screen("look", choice=choice)
        state = screen("look", choice="custom")
        check(options(state) == own and options(state, "shown") == shown, f"Custom again after {choice}: the player's own values")
        check(screen.values() == values and settings.read_bytes() == kept, f"Custom again after {choice}: the settings file is the same, byte for byte")
    screen("finish")
    check(not screen()["active"] and settings.read_bytes() == kept, "Done on Custom with nothing changed: the same file")
    to_look()
    screen("look", choice="enhanced")
    screen("look", choice="custom")
    lines = settings_file(settings)
    screen("option", key="ui_menus", value="0" if flip == "1" else "1")
    now = settings_file(settings)
    changed = {k for k in {*lines, *now} if lines.get(k) != now.get(k)}
    check(changed == {"ui_menus"}, f"an option changed there writes its own key only ({changed})")
    screen("look", choice=DATA["preselected"])
    screen("finish")
    check(screen()["look"] == DATA["preselected"], "Done on a set applies it")
    game.close()
    saved = settings_file(settings)
    want = expected(DATA["preselected"], detected) if DATA["preselected"] != "custom" else {}
    wrong = {k: (saved[k], v) for k, v in want.items() if k in saved and not same(saved[k], v)}
    check(not wrong, f"settings.cfg has the set's values {wrong or ''}")
    check(saved.get("remember_window") == "1" and saved.get("window_rect", "").split()[2:] == ["1280", "720"], "and the window's size")
    check(not [k for k in saved if "look" in k or "choice" in k], "and no key for the choice")

    # ---- the graphics card's class ----
    classes = {}
    for name in ("integrated", "discrete"):
        game, screen, _ = launch(name, ROOD_GPU_CLASS=name)
        state = screen.wait(lambda s: not s["running"])
        check(state["unpacked"] and state["can_next"], f"{name}: with a whole tree the image is not needed")
        screen("next")
        screen("next")
        classes[name] = screen()["detected"]
        screen("look", choice="enhanced")
        screen("apply")
        wrong = differ(screen.values(), expected("enhanced", classes[name]))
        check(not wrong, f"{name}: Enhanced has what this card was detected for {wrong or ''}")
        game.close()
    check(classes["integrated"] != classes["discrete"], f"another graphics card, other values ({classes})")
    shutil.rmtree(root)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: from no game files to the title through the setup screen")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
