#!/usr/bin/env python3
"""The save list's pictures: DATA > SAVE at a save point takes a picture of the room (the save point, the HUD and the
menus left out), stores it next to the JSON, and the list shows it; Continue goes straight to the list of saves.

    python3 pc/tests/save_picture_smoke.py [--card pc/build/test-saves] [--out DIR]

Continues from a private copy of the card into a temporary save folder (pc/save is never touched). Checks: Continue
shows the list of saves without a card step (the game's own first Circle loads the newest save); DATA > SAVE > the NEW
row writes the save and its picture file (a PNG, the size and version in the JSON); the picture differs from a frame
of the same room with the HUD and the save point shown; deleting the picture (an old save) leaves the save loading
from Continue; the saves list in the dev panel's order (newest first). While the picture is taken the window presents at every
vsync and only frames a run without it presents; the menu's fade holds for it and opens whole after, holds for none with
save_picture 0, and a rewind during the wait leaves no hold behind (the Status menu's fade opens whole). A rewind on the save list
keeps the NEW row's picture, and the save made after it has its picture. Each row of the title's list and the Data
screen's shows its own save's picture.
--out keeps frames for looking (game imagery: keep it out of git)."""
import argparse
import json
import os
import pathlib
import shutil
import struct
import sys
import tempfile
import traceback

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game, save_copy  # noqa: E402
import card_fixtures as cf  # noqa: E402
import checkpoints  # noqa: E402
from ui_data_smoke import menu7_driver, GAMETIME  # noqa: E402
from menu_nav import DATA_COMMAND, top_command  # noqa: E402

STATUS_COMMAND = 4  # the top level's STATUS row (its background fades as DATA's does)


def launch(out, name, env, window="960x720", settings=""):
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = dict(env, ROOD_WINDOW=window, ROOD_LIGHTS=str(lights), ROOD_GI="0")
    if settings:
        cfg = out / f"{name}.cfg"
        cfg.write_text(settings)
        env["ROOD_SETTINGS"] = str(cfg)
    game = Game.launch(fast=True, log=out / f"{name}.log", extra_env=env,
                       socket_path=f"/tmp/rood-save-picture-{name}-{os.getpid()}.sock")
    game.call("graphics", interpolate=False)
    game.call("ui_menu", modern=False)
    return game


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--out")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "save_picture"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    try:
        with cf.card_guard(out / "cards", source=card) as cards:
            run(cards, out, check)
    except Exception as e:  # noqa: BLE001
        traceback.print_exc()
        check(False, f"{type(e).__name__}: {e}")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


def run(cards, out, check):
    saves = out / "saves"
    slot1 = saves / "slot1"
    imported = out / "import1.mcd"
    save_copy(cards.card1, imported)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves),
           "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": ""}
    at = checkpoints.CHECKPOINTS["save_room"][1]

    game = launch(out, "first", env)
    try:
        checkpoints._drive(game, "save_room", at)  # Continue: Start, then the list (no card step), the newest save
        check(game.state()["player"] is not None, "Continue reaches the room with the list of saves alone (no card step)")
        game.run(60)
        circle = game.call("fast_travel")["state"]["circle"]
        shown = out / "room-shown.png"
        game.present_screenshot(shown)
        menu = menu7_driver(game, "P", out, modern=False)
        menu.open_data()
        writes = menu.writes()
        menu.chooser(0)
        menu.file_rows(0)
        menu.confirm_pad()
        menu.wait(lambda: menu.writes() > writes, "the save written")
        menu.g.run(30)
        game.present_screenshot(out / "list-after-save.png")
    finally:
        game.close()
    jsons = sorted(slot1.glob("*.json"), key=lambda p: p.stat().st_mtime)
    newest = jsons[-1]
    doc = json.loads(newest.read_text())
    picture = doc.get("picture")
    check(picture is not None and picture.get("version") == 1, f"the save's JSON names its picture ({picture})")
    files = [p for p in slot1.iterdir() if p.stem.startswith(newest.stem) and p.suffix == ".png"]
    check(len(files) == 1, f"the picture file is next to the save ({[p.name for p in files]})")
    if files:
        image = Image.open(files[0]).convert("RGB")
        check((image.width, image.height) == (picture["width"], picture["height"]) and image.width >= image.height,
              f"the picture is the size the JSON says ({image.size})")
        a = np.asarray(image.resize((320, 160)), dtype=np.int16)
        full = Image.open(shown).convert("RGB")
        w, h = full.size
        ch = min(h, w // 2)
        cw = ch * 2
        crop = full.crop(((w - cw) // 2, (h - ch) // 2, (w + cw) // 2, (h + ch) // 2)).resize((320, 160))
        diff = np.abs(a - np.asarray(crop, dtype=np.int16)).sum(axis=2)
        check(float((diff > 60).mean()) > 0.002,
              f"the picture differs from the room with the HUD and the save point shown ({(diff > 60).mean():.4f})")
        check(float(a.mean()) > 8, f"the picture is not black (mean {a.mean():.1f})")
        image.save(out / "picture.png")
        files[0].rename(out / "removed.png")  # an old save: no picture
        doc = json.loads(newest.read_text())
        doc.pop("picture")
        newest.write_text(json.dumps(doc))

    game = launch(out, "second", env)
    try:
        checkpoints._drive(game, "save_room", at)
        h, m = game.data("vs_main_gametime", 4)[3], game.data("vs_main_gametime", 4)[2]
        check((h, m) == (GAMETIME[3], GAMETIME[2]), f"a save without a picture loads from Continue ({h}:{m:02d})")
        game.run(60)
        after = game.call("fast_travel")["state"]["circle"]
        check(after == circle, f"the loaded save stands on the save point it was saved on (circle {circle} -> {after})")
    finally:
        game.close()
    extra_checks(cards, out, check)


def save_once(cards, out, name, settings, window, burst=0, list_shot=False, stick=None, env=None):
    """One run from the save room: DATA > SAVE > NEW under `settings` (settings file lines) in a `window`. Returns the
    stored picture, the window's presented frames of the Data entry (burst) and the list's picture (list_shot)."""
    saves = out / f"saves-{name}"
    shutil.rmtree(saves, ignore_errors=True)
    imported = out / f"import-{name}.mcd"
    save_copy(cards.card1, imported)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves),
           "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": "", **(env or {})}
    at = checkpoints.CHECKPOINTS["save_room"][1]
    game = launch(out, name, env, window, settings)
    result = {"frames": [], "list": None, "fades": [], "saved": False}
    try:
        checkpoints._drive(game, "save_room", at)
        game.run(60)
        if stick:  # the player's camera turned (the right stick) before the Data screen opens
            game.call("input", right_stick=stick, vsyncs=60)
            game.run(90)
        game.present_screenshot(out / f"{name}-room.png")
        result["room"] = out / f"{name}-room.png"
        result["circle"] = game.call("fast_travel")["state"]["circle"]
        result["rooms"] = game.call("rooms")["rooms"]
        menu = menu7_driver(game, "P", out, modern=False)
        if burst:
            game.call("present_dump", path=str((out / f"{name}-burst.ppm").resolve()), count=burst)
        # (the window's presents at every vsync of the Data entry: the longest run of vsyncs with none; the menu's fade and its hold)
        run, presents, gap, held, fades = game.run, game.status()["presents"], 0, 0, []

        def stepped(n=1, *a, **k):
            nonlocal presents, gap, held
            r = None
            for _ in range(n):
                r = run(1, *a, **k)
                now = game.status()["presents"]
                gap = 0 if now != presents else gap + 1
                presents, held = now, max(held, gap)
                fades.append(fade_and_hold(game))
            return r
        game.run = stepped
        menu.open_data()
        game.run = run
        result["held"], result["fades"] = held, fades
        writes = menu.writes()
        menu.chooser(0)
        menu.file_rows(0)
        if list_shot:
            game.run(30)
            game.present_screenshot(out / f"{name}-list.png")
            result["list"] = out / f"{name}-list.png"
        menu.confirm_pad()
        menu.wait(lambda: menu.writes() > writes, "the save written")
        result["saved"] = True
        menu.g.run(30)
        if list_shot:
            game.present_screenshot(out / f"{name}-list-saved.png")
            result["list_saved"] = out / f"{name}-list-saved.png"
        result["frames"] = sorted(out.glob(f"{name}-burst.ppm.*.ppm"))
    finally:
        game.close()
    pngs = sorted((saves / "slot1").glob("*.png"))
    result["picture"] = pngs[-1] if pngs else None
    return result


def fade_and_hold(game):
    """The main menu's background fade step and its hold for the save's picture (MAINMENU 58EC.c pc_mainmenu_picture_hold)."""
    return (struct.unpack("<i", game.data("vs_mainMenu_backgroundFadeStep", 4))[0],
            struct.unpack("<i", game.data("pc_mainmenu_picture_hold", 4))[0])


def no_hold_checks(cards, out, check):
    """Where no picture is taken (save_picture 0), the menu's fade does not wait for one: no hold, the fade opens to its end, and
    the save is written without a picture."""
    for name, settings in (("none", "save_picture 0\n"),):
        r = save_once(cards, out, name, settings, "960x720")
        holds = sorted({h for _, h in r["fades"]})
        check(r["picture"] is None and r["saved"], f"{name}: the save is written without a picture (picture {r['picture']})")
        check(holds == [0] and r["fades"] and r["fades"][-1][0] == 16,
              f"{name}: the menu's fade does not hold and opens whole (holds seen {holds}, last step {r['fades'][-1][0] if r['fades'] else None})")


def rewind_checks(cards, out, check):
    """The fade's hold is the game's state: a rewind while the capture waits for the still menu puts it back with the menu, and
    the next menu's fade (Status) opens whole."""
    saves = out / "saves-rewind"
    imported = out / "import-rewind.mcd"
    save_copy(cards.card1, imported)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": ""}
    game = launch(out, "rewind", env)
    try:
        checkpoints._drive(game, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
        game.run(60)
        game.mark()
        menu = menu7_driver(game, "R", out, modern=False)
        game.press("triangle", vsyncs=3, settle=40)
        top_command(game, DATA_COMMAND)
        game.press("circle", vsyncs=3, settle=0)
        armed = False
        for _ in range(300):  # (the Data screen asks for the picture, and it waits for the still menu: MENU7 state 15)
            if fade_and_hold(game)[1] == -1 and menu.menu7_state() == 15:
                armed = True
                break
            game.run(1)
        check(armed, "the Data screen at the save point waits for the menu to stand still (the fade held)")
        game.rewind()
        check(fade_and_hold(game)[1] == 0, f"the rewind puts the hold back with the menu ({fade_and_hold(game)})")
        game.run(30)
        game.press("triangle", vsyncs=3, settle=40)
        top_command(game, STATUS_COMMAND)
        game.press("circle", vsyncs=3, settle=0)
        steps = []
        for _ in range(120):
            game.run(1)
            steps.append(fade_and_hold(game))
            if steps[-1][0] == 16:
                break
        check(steps and steps[-1] == (16, 0), f"after the rewind the Status menu's fade opens whole ({steps[-1] if steps else None}, "
              f"{len(steps)} vsyncs)")
    finally:
        game.close()


def rewind_list_checks(cards, out, check):
    """The picture just taken is the game's to name (its token, MENU7 _pcPictureToken): on the save list a rewind of a second whose
    timeline holds the capture keeps the NEW row's picture drawn, and the save made after it has its picture."""
    saves = out / "saves-rewind-list"
    imported = out / "import-rewind-list.mcd"
    save_copy(cards.card1, imported)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": ""}
    game = launch(out, "rewind-list", env)

    def box(path):  # the list's first row's picture box (the NEW row's, saving), in the 960 x 720 window
        return np.asarray(Image.open(path).convert("RGB").crop((4, 236, 188, 326)), dtype=np.float32)
    try:
        checkpoints._drive(game, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
        game.run(60)
        menu = menu7_driver(game, "L", out, modern=False)
        menu.open_data()
        writes = menu.writes()
        menu.chooser(0)
        menu.file_rows(0)
        game.run(30)
        game.present_screenshot(out / "rewind-list-before.png")
        game.mark()
        game.run(60)
        game.rewind()  # (a second back: the list, its capture in the timeline)
        game.run(30)
        game.present_screenshot(out / "rewind-list-after.png")
        a, b = box(out / "rewind-list-before.png"), box(out / "rewind-list-after.png")
        check(float(a.std()) > 12, f"the NEW row shows the picture just taken (box spread {a.std():.1f})")
        check(float(np.abs(a - b).mean()) < 1.0, f"after the rewind the NEW row's picture is still drawn ({np.abs(a - b).mean():.2f} levels apart)")
        menu.confirm_pad()
        menu.wait(lambda: menu.writes() > writes, "the save written")
    finally:
        game.close()
    jsons = sorted((saves / "slot1").glob("*.json"), key=lambda p: p.stat().st_mtime)
    doc = json.loads(jsons[-1].read_text()) if jsons else {}
    pngs = [p for p in (saves / "slot1").glob("*.png") if jsons and p.stem.startswith(jsons[-1].stem)]
    check(doc.get("picture") is not None and len(pngs) == 1, f"the save made after the rewind has its picture ({doc.get('picture')}, {[p.name for p in pngs]})")


def own_picture_checks(cards, out, check):
    """Three saves with a plain red, green and blue picture: every row shows its own, at the title and in the Data screen."""
    r = save_once(cards, out, "rows", "save_picture 1\n", "960x720")
    slot1 = out / "saves-rows/slot1"
    if not r["picture"]:
        return check(False, "a save with a picture to copy")
    source, size = r["picture"].with_suffix(".json").read_bytes(), Image.open(r["picture"]).size
    for path in slot1.iterdir():
        path.unlink()
    for number, colour in enumerate(((220, 0, 0), (0, 220, 0), (0, 0, 220)), 1):
        (slot1 / f"BASLUS-01040VAG{number}.json").write_bytes(source)
        Image.new("RGB", size, colour).save(slot1 / f"BASLUS-01040VAG{number}.png")

    def colours(path):  # of the list's three rows: the picture box left of the file number, 960 x 720
        shot = np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)
        means = [shot[y:y + 80, 8:120].mean(axis=(0, 1)) for y in (240, 368, 496)]
        return ["RGB"[int(m.argmax())] if m.max() > 30 and m.max() > 3 * np.sort(m)[1] else "-" for m in means]
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(out / "saves-rows"), "ROOD_SAVE_IMPORT1": "", "ROOD_SAVE_IMPORT2": ""}
    game = launch(out, "rows-list", env)
    try:
        checkpoints._title(game)
        game.press("start", vsyncs=4, settle=90)
        game.press("circle", vsyncs=3, settle=90)
        game.present_screenshot(out / "rows-title.png")
        title = colours(out / "rows-title.png")
        check(sorted(title) == ["B", "G", "R"], f"the title's rows show each its own picture ({title})")
    finally:
        game.close()
    game = launch(out, "rows-data", env)
    try:
        checkpoints._drive(game, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
        game.run(60)
        menu = menu7_driver(game, "O", out, modern=False)
        menu.open_data()
        menu.chooser(0)
        menu.file_rows(0)
        game.run(30)
        game.present_screenshot(out / "rows-data.png")
        data = colours(out / "rows-data.png")  # (the NEW row first: the room's picture)
        check(data[1:] == title[:2], f"the Data screen's rows show each its own picture ({data}, the title's {title})")
    finally:
        game.close()


CAMERAS = ROOT / "pc/assets/save_pictures/cameras.json"


def cameras_checks(on, out, check, cards):
    """The picture is taken from the camera the data gives the save location, not the player's: the same save point saved
    with the player's camera turned gives the same picture; the table's entries all name rooms that exist."""
    table = json.loads(CAMERAS.read_text())["locations"]
    rooms = {(r["zone"], r["room"]) for r in on["rooms"]}
    bad = [k for k, v in table.items() if not (len(v["room"]) == 2 and tuple(v["room"]) in rooms
                                               and len(v["position"]) == 3 and len(v["target"]) == 3)]
    check(table and not bad, f"the camera table loads, every entry names a room that exists ({len(table)} entries, bad {bad})")
    location = on["circle"]
    check(str(location) in table, f"the save room's location {location} has a camera in the table")
    turned = save_once(cards, out, "turned", "save_picture 1\n", "960x720", stick=[1.0, 0.0])
    moved = float(np.abs(small(turned["room"]) - small(on["room"])).mean())
    check(moved > 6.0, f"the player's camera is not where it was ({moved:.1f} levels between the two rooms)")
    plain = Image.open(on["picture"]).convert("RGB")
    other = Image.open(turned["picture"]).convert("RGB")
    check(plain.size == other.size, f"both pictures are the same size ({plain.size})")
    pa = np.asarray(plain, dtype=np.float32)
    pb = np.asarray(other, dtype=np.float32)
    diff = float(np.abs(pa - pb).mean())
    check(diff < 1.0, f"the picture does not depend on the player's camera at the save point ({diff:.2f} levels apart on average)")
    # no region differs: a wall the room cut away for one camera and not the other is a block of the picture
    h, w = pa.shape[:2]
    block = np.abs(pa - pb)[: h // 32 * 32, : w // 32 * 32].mean(axis=2).reshape(h // 32, 32, w // 32, 32).mean(axis=(1, 3))
    check(float(block.max()) < 20.0, f"no 32 x 32 block of the two pictures differs by 20 levels ({block.max():.1f} at most)")
    plain.save(out / "camera-a.png")
    other.save(out / "camera-b.png")


def small(path, size=(160, 120)):
    return np.asarray(Image.open(path).convert("RGB").resize(size, Image.BILINEAR), dtype=np.float32)


def extra_checks(cards, out, check):
    # The capture does not reach the window: every image the window presents around Data entry (the hidden room's frames
    # would be the room without its HUD) is one a run without the picture presents too.
    on = save_once(cards, out, "on", "save_picture 1\n", "960x720", burst=240)
    # (the run without it waits for the still menu at the fade's black as a capture does, and takes none: ROOD_SAVE_PICTURE_REFERENCE)
    off = save_once(cards, out, "off", "save_picture 1\n", "960x720", burst=240, env={"ROOD_SAVE_PICTURE_REFERENCE": "1"})
    check(on["picture"] is not None and off["picture"] is None, "the picture is kept with save_picture 1, none without the capture")
    # The window presents on while the picture is taken (vk_present.c present_kept): no vsync of the Data entry goes by without an image
    # (the window held its last for 13 vsyncs when the capture's presents went offscreen and none to the window).
    check(-1 in {h for _, h in on["fades"]} and on["fades"][-1] == (16, 0),
          f"the menu's fade holds for the picture and then opens whole (last {on['fades'][-1] if on['fades'] else None})")
    # The hold lasts the capture's tail (save_picture_settle + 1 game frames, its last presents offscreen) with the fade at its held
    # step, and the window's first new image after the kept still shows that step, not the fade several steps on.
    tail = 3 + 1
    fades = on["fades"]
    at = next((i for i in range(1, len(fades)) if fades[i - 1][1] == -1 and fades[i][1] > 0), None)
    after = fades[at:] if at is not None else []
    span = next((n for n, (_, h) in enumerate(after) if h == 0), len(after))
    steps = {f for f, _ in after[:span]}
    check(at is not None and span >= tail and len(steps) == 1 and fades[at - 1][0] in steps,
          f"the fade stays at its held step through the capture's tail ({span} vsyncs of hold after the picture, at least {tail}; "
          f"steps {sorted(steps)}, held at {fades[at - 1][0] if at else None})")
    check(on["held"] <= 1 and off["held"] <= 1, f"the window presents at every vsync of the Data entry (longest run without: "
          f"{on['held']} with the picture, {off['held']} without)")
    a = [small(f) for f in on["frames"]]
    b = [small(f) for f in off["frames"]]
    check(len(a) > 20 and len(b) > 20, f"presented frames recorded around Data entry ({len(a)} with, {len(b)} without)")
    if len(a) > 2 and len(b) > 2:
        # (the kept still: the longest run of one image; the run without the picture's images in order, each where it changed)
        def diff(x, y):
            return float(np.abs(x - y).mean())
        runs, start = [], 0
        for i in range(1, len(a) + 1):
            if i == len(a) or diff(a[i], a[i - 1]) > 0.05:
                runs.append((i - start, start, i))
                start = i
        length, _, end = max(runs)
        if end < len(a):
            distinct = [0] + [i for i in range(1, len(b)) if diff(b[i], b[i - 1]) > 0.05]
            kept = min(distinct, key=lambda i: diff(b[i], a[end - 1]))
            first = min(distinct, key=lambda i: diff(b[i], a[end]))
            skipped = [i for i in distinct if kept < i < first]
            check(first > kept and not skipped and diff(b[first], a[end]) < 1.0,
                  f"the window's first new image after the kept still ({length} vsyncs) is the next one the run without the "
                  f"picture shows ({len(skipped)} of its images skipped, {diff(b[first], a[end]):.2f} levels from it)")
    worst = max((min(float(np.abs(x - y).mean()) for y in b) for x in a), default=99.0)
    # (the hidden room without its HUD is over 12 levels from any frame of the run without it; the list sliding in a few frames later is a few)
    check(worst < 4.0, f"every frame presented while the picture is taken is one of the run without it (worst {worst:.2f} levels)")

    # The stored picture is save_picture_size, whatever the window.
    size = Image.open(on["picture"]).size
    check(size == (1280, 640), f"the picture is save_picture_size, not the window's ({size})")
    custom = save_once(cards, out, "size", "save_picture_size 960 540\n", "640x480")
    csize = Image.open(custom["picture"]).size if custom["picture"] else None
    check(csize == (960, 540), f"save_picture_size 960 540 in a 640 x 480 window ({csize})")

    # The save point's own light is left out of the capture, the rest of the picture is the room's.
    lit = save_once(cards, out, "lit", "save_picture_light_strength 0\n", "960x720")
    pa, pb = np.asarray(Image.open(on["picture"]).convert("RGB"), dtype=np.float32), np.asarray(
        Image.open(lit["picture"]).convert("RGB"), dtype=np.float32)
    h, w = pa.shape[:2]
    pool = (slice(int(h * 0.5), int(h * 0.95)), slice(int(w * 0.1), int(w * 0.55)))
    blue = lambda p: float((p[pool][..., 2] - p[pool][..., 0]).mean())  # noqa: E731
    check(blue(pb) > 6 and blue(pa) < 2,
          f"the floor pool of the save point's light: blue excess {blue(pb):.1f} with it, {blue(pa):.1f} left out")
    far = (slice(0, int(h * 0.15)), slice(0, w))
    check(float(np.abs(pa[far] - pb[far]).mean()) < 1.0,
          f"the rest of the room is the same ({np.abs(pa[far] - pb[far]).mean():.2f} levels at the far wall)")

    cameras_checks(on, out, check, cards)
    no_hold_checks(cards, out, check)
    rewind_checks(cards, out, check)
    rewind_list_checks(cards, out, check)
    own_picture_checks(cards, out, check)

    # At 4K the list's row shows the stored picture itself: detail well beyond its 64 x 32 copy.
    big = save_once(cards, out, "big", "save_picture 1\n", "3840x2160", list_shot=True)
    check(big["list"] is not None, "the list captured at 3840 x 2160")
    if big["list"]:
        shot = Image.open(big["list_saved"] if big.get("list_saved") else big["list"]).convert("RGB")
        W, H = shot.size
        view_w = int(H * 4 / 3)
        scale = view_w / 960
        x0 = (W - view_w) // 2
        # the newest row's picture box (64 x 32 at 3x in the 960 x 720 picture: the list's first row)
        box = np.asarray(shot.crop((x0 + int(4 * scale), int(236 * scale), x0 + int(188 * scale), int(326 * scale))), dtype=np.float32)
        bh, bw = box.shape[:2]
        coarse = np.asarray(Image.fromarray(box.astype(np.uint8)).resize((64, 32), Image.BOX).resize((bw, bh), Image.NEAREST), dtype=np.float32)
        detail = float(np.abs(box - coarse).mean())
        check(detail > 2.5, f"the row's picture box holds detail beyond 64 x 32 at 4K ({detail:.2f} levels from its 64 x 32 average)")


if __name__ == "__main__":
    sys.exit(main())
