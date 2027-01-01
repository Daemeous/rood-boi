#!/usr/bin/env python3
"""Modern menus, the native Data screen (pc/src/ui/data_bridge.c, ui_data.cpp,
ui_data_draw.cpp, data_plan.c; MENU7 hooks in pc/src/game/MENU/MENU7.PRG/260.c):
the game's own save / load screen runs unchanged under a native frame; its
drawing is gated, clicks become pad presses MENU7 reads as the player's, its
statics are published for the frame.

    python3 pc/tests/ui_data_smoke.py [--card pc/build/test-saves] [--out DIR] [--cases 1,2,...]

Save safety: everything runs inside card_fixtures.card_guard (the player's
cards hashed before and after; ROOD_CARD1 / ROOD_CARD2 temp copies set
before any launch: the game imports them into its own save folders, which
the list of saves shows together); every process gets its own copies and
save folders under OUT/ui_data.
Skipped (77) without a card, or when the card's save room is not a save
point (vs_field_currentSavePointId() 0: the frame's at_point).

Parity: process A runs the original screen (ui_menus off), B the native
one by pad, C the native one by the mouse (real SDL events through the
system RPC, 960x720: layout units are pixels). Save and Load show the list of
saves at once (every save, the NEW row first in Save, no card step). A save's bytes depend on the
keystream (_keystreamState: the key and the encoding) and the play time:
each process pins both at the vsync MENU7 takes the file's confirm (its
cursor gone), so the same frames follow in every process.

Cases:
  1 open through the shell: the chooser (ops), the DATA title off screen
    (item 6 at x 320), MENU7's drawing gated, the HUD held out
  2 save parity (pad): A and B save to the NEW row (file 2) on card 1: the
    128 KiB exported images byte-identical (the decoded difference reported
    as info when not), one data write, no .tmp left, only file 2's blocks
    changed
  3 the mouse (C): hover changes nothing, Save clicked (the list comes up
    by itself), the NEW row double-clicked and clicked while saving (one
    write, busy drops), Continue, a right click goes back; still one write
    after the close, only file 2's blocks changed, the image byte-identical
    to A's
  4 overwrite: No leaves the saves as they were; Yes changes only that
    file, exactly one write (also after Continue and the close)
  5 load parity (a second card of three saves is imported with the first's:
    the list shows all four, newest first; its file 2, an older generation
    with its own play time hours, is on its own row): A and B load it by pad,
    C by the mouse (Load, a right click back, Load again, the row clicked);
    the play time hours in RAM are file 2's; after the jump every block
    _applyLoadedSaveFile writes is equal (the RAM span; the snapshot hashes
    are reported: the menu paths' own state differs); no frame nor session
    left; nothing native over the loading screen
  6 errors: writes refused (card fail_writes: no NEW row offered, an
    overwrite saveFailed, the saves as before); a corrupt save on the other
    card (refused at import, never listed, the source card unchanged); no
    saves at all (Load: the message, dismissed, nothing written; Save: only
    the NEW row, a save makes file 1); the list scrolls (more saves than the
    frame shows: the cursor's row always on screen, the last row reached)
  7 exits: Cross back to the shell's System list on Data (currentMenu 0,
    cursorMemory and the cursor memories as the original's), Triangle closes
    (0x3F), the background fade and the HUD flag back

--out keeps screenshots there (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import card_fixtures as cf  # noqa: E402
from menu_nav import DATA_COMMAND, top_command  # noqa: E402

CLOSED = 0x3F
DATA_MENU = 7 | 0x40
PTR = 8 if os.environ.get("ROOD_ARCH") == "64" else 4
MENU7_SECTION = "rood_ovl_menu_menu7_prg"
MENU7_STATICS = ("_fileMenuScreenFade", "_selectCursorXy", "_fileMenuElements", "_pcCount", "_pcSlots", "_pcFileNo")
# a menu item (Game.layout menuItem_size): x at +20
KEY = 0x2468ACE1
GAMETIME = bytes([0, 45, 23, 1])  # vs_main_gametime: 1:23:45
# _applyLoadedSaveFile's blocks: vs_main_scoredata .. vs_main_inventoryIndices (one span of main's data)
SPAN = (0, 0x1C40)  # offsets in _applyLoadedSaveFile's span
# The span's globals in the save layout (offsets from SPAN[0]); read by symbol, as a global that moved out of guest RAM is not at its
# guest address: the bytes are concatenated in the PS1's order, so an offset in the span is still the PS1 offset.
SPAN_GLOBALS = (("vs_main_scoredata", 0x0), ("vs_main_actionsLearned", 0x118), ("vs_main_mapStatus", 0x138),
                ("vs_main_settings", 0x180), ("vs_main_artsStatus", 0x1a0), ("vs_state_currentRoomStateSlot", 0x1c4),
                ("vs_state_ashleySnapshot", 0x1c8), ("vs_main_inventory", 0x2c8), ("vs_state_savedEntryDoor", 0x11c8),
                ("vs_main_gametime", 0x11d4), ("vs_state_recentRoomEnemyStates", 0x11d8), ("vs_main_stateFlags", 0x16f8),
                ("vs_main_inventoryIndices", 0x1b38))
GAMETIME_AT = 0x11D4  # vs_main_gametime's offset in the span


def menu7_symbols():
    """MENU7's statics by name (<overlay>:<name>: other overlays have statics of the same name)."""
    return {n: f"{MENU7_SECTION}:{n}" for n in MENU7_STATICS}


class Timeout(Exception):
    pass


class Session:
    def __init__(self, name, out, card1, card2=None, modern=True, shots=False):
        self.name, self.out, self.shots, self.modern = name, out, shots, modern
        self.card1 = out / f"{name}-card1.mcd"
        save_copy(card1, self.card1)
        self.card2 = out / f"{name}-card2.mcd"
        self.card2.unlink(missing_ok=True)
        if card2:
            save_copy(card2, self.card2)
        real = {p.resolve() for p in cf.player_cards()}
        assert self.card1.resolve() not in real and self.card2.resolve() not in real
        lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
        env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0",
               "ROOD_CARD2": str(self.card2)}
        # (two sessions at once: each its own socket; run.py puts one ROOD_RPC in the environment, which a launch without a socket_path takes)
        self.g = launch_at("save_room", card=self.card1, fast=True, log=out / f"{name}.log", extra_env=env,
                           socket_path=f"/tmp/rood-ui-data-{name}-{os.getpid()}.sock")
        self.g.call("graphics", interpolate=False)
        self.g.call("ui_menu", modern=bool(modern))
        # a resumed checkpoint has not read the card yet (the game imports a card's saves on its first use): the saves are
        # in the folder from here on, as after a boot through the title
        self.card_snapshot()
        self.m7 = menu7_symbols()

    def documents(self, slot=0):
        folder = self.g.save_dir / f"slot{slot + 1}"
        return {path.name: path.read_bytes() for path in folder.glob("*.json")}

    def card_snapshot(self, slot=0):
        path = self.out / f"{self.name}-export{slot + 1}.mcd"
        path.unlink(missing_ok=True)
        result = self.g.call("card", slot=slot, export=str(path))
        if result["done"] != 1:
            raise RuntimeError(result["message"])
        return path.read_bytes()

    def close(self):
        self.g.close()

    # ---- reads ----
    def ui(self):
        return self.g.call("ui_menu")

    def data(self):
        return self.ui().get("data")

    def u8(self, name):
        return self.g.data(name, 1)[0]

    def current_menu(self):
        return self.u8("vs_battle_menuState")

    def menu7_state(self):
        return self.u8("vs_battle_submenuStates[7]")

    def cursor(self):
        v = struct.unpack("<I", self.g.data(self.m7["_selectCursorXy"], 4))[0]
        return v & 0xFFFF, v >> 16, v

    def file_cursor(self):
        """The list row the hand is on (the row element whose y is under the hand), -1 when there is no hand."""
        x, y, v = self.cursor()
        if not v or x != 24:
            return -1
        for j in range(5, 10):
            if self.g.value(self.m7["_fileMenuElements"] + f"[{j}].y") == y + 10 \
                    and self.g.value(self.m7["_fileMenuElements"] + f"[{j}].state") != 0:
                return self.g.value(self.m7["_fileMenuElements"] + f"[{j}].slotId")
        return -1

    def rows(self):
        """The list's rows as MENU7 holds them: (folder, file number), the NEW row first in Save."""
        n = struct.unpack("<i", self.g.data(self.m7["_pcCount"], 4))[0]
        return list(zip(self.g.data(self.m7["_pcSlots"], n), self.g.data(self.m7["_pcFileNo"], n))) if n else []

    def row_of(self, folder, file):
        return self.rows().index((folder, file))

    def writes(self):
        return self.g.call("card")["writes"]

    def draws_at_once(self, vsyncs=30):
        """The draws at once that reach the frame in `vsyncs` (MENU7's file list and its title are drawn so)."""
        self.g.call("kept_runs", reset=True)
        self.g.run(vsyncs)
        return self.g.call("kept_runs")["made"]

    def hud(self):
        return self.u8("vs_battle_hudHidden")

    def title_x(self):
        return self.g.value("vs_battle_menuItems[6].x") if self.g.value("vs_battle_menuItems") else None

    def span(self):
        ends = [a for _, a in SPAN_GLOBALS[1:]] + [SPAN[1]]
        return b"".join(self.g.data(name)[:end - a].ljust(end - a, b"\0") for (name, a), end in zip(SPAN_GLOBALS, ends))  # (each global whole, padded to its slot)

    def exit_state(self):
        g = self.g
        return {"currentMenu": self.current_menu(), "settings": g.data("vs_main_settings", 32),
                "cursorMemories": g.data("vs_menu_frameworkMenuMemory", 0x90), "hud": self.hud(),
                "fade": struct.unpack("<i", g.data("vs_mainMenu_backgroundFadeStep", 4))[0]}

    def shot(self, name):
        if self.shots:
            self.g.present_screenshot(self.out / f"{self.name}-{name}.png")

    # ---- waits ----
    def wait(self, pred, what, limit=900, step=2):
        for _ in range(limit // step):
            if pred():
                return
            self.g.run(step)
        raise Timeout(f"{self.name}: {what}")

    def wait_phase(self, phase, limit=900):
        self.wait(lambda: (self.data() or {}).get("phase") == phase, f"phase {phase} "
                  f"({(self.data() or {}).get('phase')})", limit)

    def press(self, button, settle=6):
        self.g.press(button, vsyncs=3, settle=settle)

    # ---- the pointer: real SDL events (960x720: layout units are window pixels) ----
    def target(self, kind, index):
        for h in reversed((self.data() or {}).get("hits", [])):
            if h["k"] == kind and h["i"] == index:
                r = h["r"]
                return [(r[0] + r[2]) / 2, (r[1] + r[3]) / 2]
        return None

    def move(self, xy, run=2):
        self.g.call("system", mouse=xy, button=0, wheel=0)
        self.g.run(run)

    def click(self, kind, index, run=2, button=1):
        xy = self.target(kind, index)
        if xy is None:
            raise Timeout(f"{self.name}: no {kind} {index} drawn")
        self.g.call("system", mouse=xy, button=button, down=True)
        self.g.run(1)
        self.g.call("system", mouse=xy, button=button, down=False)
        self.g.run(run)

    # ---- opening ----
    def open_data(self):
        """Triangle and the game's DATA (off), or System > Data (modern); the chooser up."""
        g = self.g
        self.press("triangle", settle=40)
        if self.modern:
            # L1: the shell's last tab (the Equipment tab on the way would rebuild the
            # bag's lists as the original Equipment screen does: not the original Data's path)
            for _ in range(10):
                if self.ui()["tab"] == "system":
                    break
                self.press("l1", settle=8)
            for _ in range(16):
                if self.ui()["row"] == "data":
                    break
                self.press("down", settle=4)
            self.press("circle", settle=2)
        else:
            top_command(g, DATA_COMMAND)  # by the game's cursor (fast travel's Magic on a Circle)
            self.press("circle", settle=2)
        self.wait(lambda: self.current_menu() == DATA_MENU and self.menu7_state() == 6, "the Data chooser")
        g.run(20 if self.modern else 90)  # the chooser takes input (the original's rows slide in first)

    # ---- MENU7 by pad (A and B alike) ----
    def chooser(self, row):
        if row:
            self.press("down", settle=4)
        self.press("circle", settle=4)

    def file_rows(self, i):
        self.wait(lambda: self.cursor()[0] == 24 and self.cursor()[2] != 0 and self.file_cursor() >= 0, "the file list")
        for _ in range(8):
            f = self.file_cursor()
            if f == i:
                return
            self.press("down" if f < i else "up", settle=4)
        raise Timeout(f"{self.name}: file {i} ({self.file_cursor()})")

    def pin_at_confirm(self, trigger):
        """trigger() starts the confirm (input that runs no vsync); at the
        vsync MENU7's cursor goes the keystream and the play time are pinned
        (the same frames follow)."""
        trigger()
        for _ in range(60):
            if self.cursor()[2] == 0:
                self.g.store("_keystreamState", KEY)
                self.g.store_data("vs_main_gametime", GAMETIME)
                return
            self.g.run(1)
        raise Timeout(f"{self.name}: the confirm was not taken")

    def confirm_pad(self):
        self.pin_at_confirm(lambda: self.g.call("input", buttons=["circle"], vsyncs=4))
        self.g.run(4)

    def to_chooser(self, limit=900):
        """Cross out of the list (or wait) until the chooser is back."""
        for _ in range(limit // 4):
            if self.menu7_state() == 6:
                return
            x, _y, v = self.cursor()
            if v and x == 24:
                self.press("cross", settle=6)
            else:
                self.g.run(4)
        raise Timeout(f"{self.name}: back at the chooser")

    def back_out(self):
        """From the chooser (or the list): Cross (back to the menu's top level)."""
        self.to_chooser()
        self.g.run(10 if self.modern else 60)
        self.press("cross", settle=10)
        self.wait(lambda: self.current_menu() == 0, "back at the top level")
        self.g.run(20)

    def close_menu(self):
        for _ in range(4):  # the original top level takes Triangle once its rows are back
            self.press("triangle", settle=30)
            if self.current_menu() != 0:
                break
        self.wait(lambda: self.current_menu() == CLOSED, f"the menu closed ({self.current_menu():#x})")
        self.g.run(10)


def menu7_driver(g, name, out, modern=False, shots=False, card1=None):
    """Session's MENU7 by pad (open_data, chooser, file_rows,
    confirm_pad, back_out, close_menu, writes) on a game launched elsewhere
    (fast_travel_smoke.py)."""
    s = Session.__new__(Session)
    s.name, s.out, s.shots, s.modern, s.card1 = name, out, shots, modern, card1
    s.g, s.m7 = g, menu7_symbols()
    return s


def changed_ranges(a, b):
    out, i = [], 0
    while i < len(a):
        if a[i] != b[i]:
            j = i
            while j < len(a) and a[j] != b[j]:
                j += 1
            out.append((i, j))
            i = j
        else:
            i += 1
    return out


def file_bytes_only(before, after, name):
    """Every changed byte is in `name`'s directory frames or blocks (after)."""
    img = bytearray(after)
    blocks = cf.files(img).get(name, [])
    allowed = [((b + 1) * cf.FRAME, (b + 2) * cf.FRAME) for b in blocks]
    allowed += [((b + 1) * cf.BLOCK, (b + 2) * cf.BLOCK) for b in blocks]
    ok = bytearray(len(after))
    for s, e in allowed:
        ok[s:e] = b"\1" * (e - s)
    return [r for r in changed_ranges(before, after) if not all(ok[r[0]:r[1]])]


def decoded_equal(a, b, name):
    """The save `name` in two images, decoded: equal but for the key and the keystream-only bytes."""
    pa = cf.decode(cf.read_file(bytearray(a), name))
    pb = cf.decode(cf.read_file(bytearray(b), name))
    return [r for r in changed_ranges(pa[:cf.SAVE_SIZE], pb[:cf.SAVE_SIZE]) if not (r[0] >= 0x180 and r[1] <= 0x184)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--out", help="keep screenshots here")
    parser.add_argument("--cases", default="1,2,3,4,5,6,7")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "ui_data"
    if out.exists() and not args.out:
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)
    cases = {int(c) for c in args.cases.split(",") if c}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    try:
        with cf.card_guard(out / "cards", source=card) as cards:
            status = run(cards, out, cases, check, bool(args.out))
    except Timeout as e:
        check(False, f"timeout: {e}")
        status = 1
    except AssertionError as e:
        check(False, str(e))
        status = 1
    if status == 77:
        return 77
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


def file_list_drawn(check, case, s, drawn):
    """MENU7's file screen draws at once: under the native screen none of it reaches the frame, on the original all does."""
    for where, n in drawn.items():
        check(n == 0 if s.modern else n > 0, f"{case}: {s.name}: {where}: the classic file list "
              f"{'stays out of the frame under the native screen' if s.modern else 'is drawn'} ({n} draws at once)")


def run(cards, out, cases, check, shots):
    base = cards.card1
    fixtures = out / "fixtures"
    fixtures.mkdir(exist_ok=True)
    multi = cf.fixture("multi", base, fixtures / "multi.mcd")
    sessions = []

    def session(name, card1=None, **kw):
        s = Session(name, out, card1 or base, shots=shots, **kw)
        sessions.append(s)
        return s

    try:
        # ---- B: the native screen by pad (cases 1, 2, 4, 7); A: the original (parity) ----
        b = session("B")
        b.open_data()
        d = b.data()
        if not d or not d.get("at_point"):
            print(f"SKIP: the save room is not a save point here ({d and d.get('at_point')})")
            return 77
        if 1 in cases:
            check(d["phase"] == "ops" and d["save_ok"] == 1 and d["visible"],
                  f"1: System > Data opens the native chooser ({d['phase']}, save_ok {d['save_ok']})")
            check(b.title_x() == 320, f"1: the DATA title stays off screen (item 6 x {b.title_x()})")
            check(b.hud() == 1, f"1: the HUD held out (vs_battle_hudHidden {b.hud()})")
            g0 = d["menu7_gated"]
            b.g.run(60)
            d = b.data()
            check(d["menu7_gated"] > g0 and d["phase"] == "ops",
                  f"1: MENU7 ran 60 vsyncs gated ({g0} -> {d['menu7_gated']} calls skipped), nothing of its own drawn")
            check(d["location_name"] != "" and d["play"] != "", f"1: this journey ({d['location_name']}, {d['play']})")
            b.shot("open")
        a = session("A", modern=False)
        a.open_data()
        check(a.data() is None, "A: the original screen, no frame (data null)")
        a_bytes = None
        exits = {}
        before = a.card_snapshot()
        for s in (a, b):
            w0 = s.writes()
            s.chooser(0)
            s.file_rows(0)  # the NEW row (file 2): the list starts with it
            check(s.rows()[0][1] == 2 and s.rows()[1:] == [(0, 1)], f"2: {s.name}: the list is the NEW row, then file 1 "
                                                                    f"({s.rows()})")
            drawn = {"the save list": s.draws_at_once()}
            s.confirm_pad()
            s.wait(lambda: s.writes() > w0, "the save written")
            drawn["after the save"] = s.draws_at_once()
            file_list_drawn(check, "2", s, drawn)
            s.press("circle", settle=10)  # dismiss "saved"
            s.back_out()
            back = s.exit_state()
            if s is b:
                u = b.ui()
                check(u["visible"] and u["tab"] == "system" and u["row"] == "data" and b.data() is None,
                      f"7: Cross: the shell's System list on Data, the frame gone ({u['tab']}, {u['row']})")
            s.close_menu()
            exits[s.name] = (back, s.exit_state())
            check(s.writes() - w0 == 1, f"2: {s.name}: one data write ({s.writes() - w0})")
            check(not pathlib.Path(str(s.card1) + ".tmp").exists(), f"2: {s.name}: no .tmp left")
        if 7 in cases:
            for i, when in enumerate(("back from Data", "closed")):
                # back at the top level the shell holds the HUD out (as for every tab), the original's
                # top level does not: compared once the menu closed
                for k in ("currentMenu", "settings", "cursorMemories", "fade") + (("hud",) if i else ()):
                    check(exits["A"][i][k] == exits["B"][i][k], f"7: {when}: {k} as the original's "
                          f"({exits['A'][i][k]!r:.40} / {exits['B'][i][k]!r:.40})")
            closed = exits["B"][1]
            check(closed["currentMenu"] == CLOSED and closed["fade"] == 0,
                  f"7: closed: 0x3F, the background fade done ({closed['currentMenu']:#x}, {closed['fade']})")
        a_bytes, b_bytes = a.card_snapshot(), b.card_snapshot()
        if 2 in cases:
            check(sorted(cf.saves(bytearray(a_bytes))) == [1, 2], f"2: A made file 2 ({sorted(cf.saves(bytearray(a_bytes)))})")
            # the keystream and the play time are pinned in every process: the images are byte-identical
            if a_bytes != b_bytes:
                print(f"info: 2: decoded, file 2 differs at {decoded_equal(a_bytes, b_bytes, cf.save_name(2))[:4]}")
            check(a_bytes == b_bytes, f"2: the card images byte-identical (A original, B native by pad; differ at "
                                      f"{changed_ranges(a_bytes, b_bytes)[:4]})")
            bad = file_bytes_only(before, b_bytes, cf.save_name(2))
            check(not bad, f"2: only file 2's frames and blocks changed ({bad[:4]})")
        a.close()

        if 4 in cases:
            b.open_data()
            b.chooser(0)
            b.file_rows(1)  # (the newest save, file 2: the NEW row is file 3 now)
            check(b.rows()[:2] == [(0, 3), (0, 2)], f"4: the list: the NEW row (file 3), then the newest save, file 2 ({b.rows()})")
            h0 = b.documents()
            b.press("circle", settle=4)
            b.wait_phase("prompt")
            d = b.data()
            check(d["prompt"] == "overwrite" and d["cancelled"] == 1, f"4: the overwrite prompt on No ({d['prompt']})")
            b.shot("overwrite")
            b.press("cross", settle=4)
            b.wait_phase("files")
            check(b.documents() == h0, "4: No: the card as before")
            before = b.card_snapshot()
            b.press("circle", settle=4)
            b.wait_phase("prompt")
            w0 = b.writes()
            # the dialog lays Yes / No side by side: Right on No stays, Left goes to Yes, Left again stays
            b.press("right", settle=4)
            check(b.data()["cancelled"] == 1, f"4: Right on No stays on No ({b.data()['cancelled']})")
            b.press("left", settle=4)
            check(b.data()["cancelled"] == 0, f"4: Left moves to Yes ({b.data()['cancelled']})")
            b.press("left", settle=4)
            check(b.data()["cancelled"] == 0, f"4: Left on Yes stays on Yes ({b.data()['cancelled']})")
            b.press("right", settle=4)
            check(b.data()["cancelled"] == 1, f"4: Right moves back to No ({b.data()['cancelled']})")
            b.press("up", settle=4)  # Up / Down still toggle, as the original
            check(b.data()["cancelled"] == 0, f"4: Up toggles to Yes ({b.data()['cancelled']})")
            b.press("circle", settle=4)
            b.wait(lambda: b.writes() > w0, "the overwrite written")
            b.wait_phase("wait")
            check(b.data()["msg"] == "saved", f"4: Yes: saved ({b.data()['msg']})")
            check(b.writes() - w0 == 1, f"4: Yes: one data write ({b.writes() - w0})")
            after = b.card_snapshot()
            bad = file_bytes_only(before, after, cf.save_name(2))
            check(after != before and not bad, f"4: Yes changes only file 2 ({bad[:4]})")
            b.press("circle", settle=10)
            b.back_out()
            b.close_menu()
            check(b.writes() - w0 == 1, f"4: still one data write after Continue and the close ({b.writes() - w0})")

        if 3 in cases:
            c = session("C")
            c.open_data()
            before_c = c.card_snapshot()
            h0 = c.documents()
            for kind, i in (("op", 1), ("op", 2)):
                xy = c.target(kind, i)
                if xy:
                    c.move(xy)
            d = c.data()
            check(d["phase"] == "ops" and d["goal"]["kind"] == "" and c.documents() == h0,
                  f"3: hover alone: nothing posted, the card unchanged ({d['goal']})")
            c.click("op", 1)
            c.wait_phase("files")
            check(c.data()["op"] == 1 and c.data()["count"] == 2,
                  f"3: Save clicked: the list comes up by itself, the NEW row and file 1 ({c.data()['count']} rows)")
            for i in range(5):
                xy = c.target("file", i)
                if xy:
                    c.move(xy, run=1)
            check(c.documents() == h0 and c.data()["phase"] == "files", "3: hover over the saves: nothing written")
            w0, drops0 = c.writes(), c.data()["busy_drops"]

            def double():
                xy = c.target("file", 0)  # the NEW row
                for _ in range(2):  # a double click
                    c.g.call("system", mouse=xy, button=1, down=True)
                    c.g.call("system", mouse=xy, button=1, down=False)
            c.pin_at_confirm(double)  # the events queue; ImGui takes one change a frame
            xy = c.target("file", 0)
            c.g.call("system", mouse=xy, button=1, down=True)  # a click while saving
            c.g.run(1)
            c.g.call("system", mouse=xy, button=1, down=False)
            c.wait(lambda: c.writes() > w0, "the mouse's save written")
            c.wait_phase("wait")
            d = c.data()
            check(c.writes() - w0 == 1 and d["busy_drops"] > drops0,
                  f"3: double click and a click while saving: one write ({c.writes() - w0}), busy drops "
                  f"{drops0} -> {d['busy_drops']}")
            c.shot("saved")
            c.click("status", 0)
            c.wait_phase("ops")
            c.g.call("system", mouse=c.target("op", 1), button=3, down=True)  # right click: back
            c.g.run(1)
            c.g.call("system", mouse=c.target("op", 1) or [480, 360], button=3, down=False)
            c.wait(lambda: c.current_menu() == 0, "the right click's back")
            check(c.ui()["visible"] and c.ui()["row"] == "data", "3: a right click goes back to the System list")
            c.close_menu()
            cb = c.card_snapshot()
            check(c.writes() - w0 == 1, f"3: still one data write after Continue, the right click and the close "
                                        f"({c.writes() - w0})")
            bad = file_bytes_only(before_c, cb, cf.save_name(2))
            check(not bad, f"3: only file 2's frames and blocks changed ({bad[:4]})")
            if a_bytes is not None:
                if cb != a_bytes:
                    print(f"info: 3: decoded, file 2 differs at {decoded_equal(a_bytes, cb, cf.save_name(2))[:4]}")
                check(cb == a_bytes, f"3: the mouse's card equals the original's (A) byte for byte (differ at "
                                     f"{changed_ranges(a_bytes, cb)[:4]})")
            c.close()

        if 5 in cases:
            spans, hashes = {}, {}
            # each fixture file has its own play time hours: the RAM after the load names the file read
            hours = cf.multi_hours(cf.stats(cf.decode(cf.read_file(bytearray(multi.read_bytes()), cf.save_name(1))))
                                   ["time"][0], 2)
            for name, modern, mouse in (("LA", False, False), ("LB", True, False), ("LC", True, True)):
                s = session(name, card2=multi, modern=modern)
                s.open_data()
                if mouse:  # Load clicked (the list comes up), a right click back, Load again, file 2's row clicked
                    s.click("op", 2)
                    s.wait(lambda: (s.data() or {}).get("phase") == "files" and s.data()["files_valid"], "the load list")
                    s.click("panel", 0, button=3)  # a right click: back to the chooser
                    s.wait_phase("ops")
                    s.click("op", 2)
                    s.wait(lambda: (s.data() or {}).get("phase") == "files" and s.data()["files_valid"], "the load list again")
                    check(s.file_cursor() == 0, f"5: {name}: the load list starts on the newest ({s.file_cursor()})")
                    row = s.row_of(1, 2)
                    s.click("file", row)
                else:
                    s.chooser(1)
                    s.wait(lambda: s.cursor()[0] == 24 and s.cursor()[2] != 0, "the load list")
                    check(s.file_cursor() == 0, f"5: {name}: the load list starts on the newest ({s.file_cursor()})")
                    check(len(s.rows()) == 4 and (1, 2) in s.rows(), f"5: {name}: every save is listed: card 1's file and "
                                                                     f"the second card's three ({s.rows()})")
                    drawn = {"the load list": s.draws_at_once()}
                    s.file_rows(s.row_of(1, 2))
                    s.confirm_pad()
                    s.wait(lambda: s.g.data(s.m7["_fileMenuScreenFade"], 1)[0] or s.current_menu() != DATA_MENU, "the load's fade", step=1)
                    drawn["the load's fade"] = s.draws_at_once(4)
                    if s.modern:
                        check(s.data()["fade"] > 0, f"5: {name}: the native screen fades ({s.data()['fade']}; the only fade, as none of MENU7's reaches the frame)")
                    file_list_drawn(check, "5", s, drawn)
                if modern:
                    s.wait(lambda: (s.data() or {}).get("msg") == "loaded", "loaded")
                    s.shot("loaded")
                s.wait(lambda: s.current_menu() != DATA_MENU, "the jump", limit=1200, step=2)
                u = s.ui()
                check(u.get("data") is None and not u["visible"], f"5: {name}: nothing native over the loading "
                                                                     f"screen (data {u.get('data')}, shell {u['visible']})")
                s.g.run(400)
                spans[name] = s.span()
                got = spans[name][GAMETIME_AT + 3]
                check(got == hours, f"5: {name}: file 2 loaded (play time hours {got}, file 2's {hours})")
                hashes[name] = s.g.call("snapshot", action="hash")
                s.g.call("snapshot", action="save", path=str((out / f"{name}.snap").resolve()))
                u = s.ui()
                check(u.get("data") is None and not u["visible"], f"5: {name}: no session nor frame after the load")
                s.close()
            for other, how in (("LB", "B native by pad"), ("LC", "C native by the mouse")):
                diff = changed_ranges(spans["LA"], spans[other])
                check(not diff, f"5: the loaded blocks equal (A original, {how}) "
                                f"{[(hex(SPAN[0] + s), e - s) for s, e in diff[:6]]}")
            # The whole state is not expected equal: the two paths differ in the menu's own state
            # (MAINMENU's row list statics and information box, the chooser's sounds and the sound
            # engine's channels and random state, MENU7's drawing in VRAM). Reported, not checked; the
            # blocks the load writes are (above). LA.snap / LB.snap: pc/tests/snapshot_diff.py.
            for k in ("heap", "images"):
                print(f"info: 5: snapshot hash {k} after the jump: "
                      f"{'equal' if hashes['LA'][k] == hashes['LB'][k] else 'differs (the menu paths)'}")

        if 6 in cases:
            errors(session, cf, fixtures, base, check)
    finally:
        for s in sessions:
            try:
                s.close()
            except Exception:
                pass
    return 0


def errors(session, cf, fixtures, base, check):
    # writes refused: the list offers no NEW row, an overwrite fails and leaves everything as it was
    e = session("E1")
    h1 = e.documents()
    before = e.card_snapshot()
    e.g.call("card", fail_writes=1)
    e.open_data()
    e.chooser(0)
    e.wait_phase("files")
    d = e.data()
    empty = d["container_empty"]
    check(e.rows() == [(0, 1)] and d["count"] == 1 and d["files"][0]["state"] >= 3,
          f"6: writes refused: no NEW row is offered, the one save is listed ({e.rows()}, {d['count']} rows)")
    e.file_rows(0)
    e.press("circle", settle=4)
    e.wait_phase("prompt")
    e.press("up", settle=4)  # Yes
    e.press("circle", settle=4)
    e.wait_phase("wait")
    d = e.data()
    check(d["msg"] == "save_failed" and "The old save is as it was." in d["msg_text"] and e.card_snapshot() == before
          and e.documents() == h1, f"6: writes refused: saveFailed, the saves as before ({d['msg']}, {d['msg_text']!r})")
    check(d["files"][0]["state"] >= 3, f"6: its row is the old save's still ({d['files'][0]})")
    e.g.call("card", fail_writes=0)
    e.press("circle", settle=10)
    e.to_chooser()
    e.g.run(60)
    d = e.data()
    check(d["phase"] == "ops" and not d["prompt"] and d["container_empty"] == empty,
          f"6: the words put away: the chooser, nothing asked, the container's mark as it was ({d['phase']}, {d['prompt']!r})")
    e.back_out()
    e.close_menu()
    check(e.documents() == h1, "6: the saves as they were through the refused save")
    e.close()

    # Corrupt imports are skipped before a save is offered for loading.
    corrupt = cf.fixture("corrupt", base, fixtures / "corrupt.mcd")
    e = session("E2", card2=corrupt)
    raw = e.card2.read_bytes()
    result = e.g.call("card", slot=1, **{"import": str(e.card2)})
    check(result["done"] == 1 and f"{cf.save_name(2)}.json" not in e.documents(slot=1),
          "6: the corrupt file was refused during import")
    check(e.card2.read_bytes() == raw, "6: the corrupt source card is unchanged")
    e.open_data()
    e.chooser(1)
    e.wait_phase("files")
    check(e.rows() == [(0, 1), (1, 1)], f"6: Load lists the readable saves only, not the corrupt one ({e.rows()})")
    e.close()

    # A card full of other games has nothing to import: the list is card 1's save and the NEW row.
    full = cf.fixture("full", base, fixtures / "full.mcd")
    e = session("E3", card2=full)
    raw = e.card2.read_bytes()
    e.open_data()
    e.chooser(0)
    e.wait_phase("files")
    check(not e.documents(slot=1) and e.card2.read_bytes() == raw and e.rows() == [(0, 2), (0, 1)],
          f"6: a full foreign card adds no save and its image is unchanged ({e.rows()})")
    e.close()

    # no saves at all: Load says so, Save offers the NEW row alone and a save makes file 1
    e = session("E4")
    for name in e.documents():
        (e.g.save_dir / "slot1" / name).unlink()
    e.open_data()
    e.chooser(1)
    e.wait_phase("wait")
    d = e.data()
    check(d["msg"] == "empty" and d["count"] == 0, f"6: no saves: Load says so ({d['msg']}, {d['count']} rows)")
    w0 = e.writes()
    e.press("circle", settle=10)
    check(e.writes() == w0, "6: dismissed (Circle), nothing written")
    e.back_out()
    e.close_menu()
    e.open_data()
    e.chooser(0)
    e.wait_phase("files")
    check(e.rows() == [(0, 1)], f"6: no saves: Save offers the NEW row alone ({e.rows()})")
    e.file_rows(0)
    e.press("circle", settle=4)
    e.wait(lambda: e.writes() > w0, "the first save")
    e.wait_phase("wait")
    check(e.data()["msg"] == "saved" and sorted(e.documents()) == ["BASLUS-01040VAG1.json"],
          f"6: no saves: a save makes file 1 ({sorted(e.documents())})")
    e.close()

    # more saves than the frame shows: the list scrolls with the cursor
    e = session("E5")
    document = e.documents()["BASLUS-01040VAG1.json"]
    for n in range(3, 10):  # files 3..9 (file 2 stays free for the NEW row)
        (e.g.save_dir / "slot1" / f"BASLUS-01040VAG{n}.json").write_bytes(document)
    e.open_data()
    e.chooser(0)
    e.wait_phase("files")
    d = e.data()
    check(e.rows()[0] == (0, 2) and d["count"] == 9 and len(d["files"]) == 5 and d["file"] == 1 and d["top"] == 0,
          f"6: scrolling: nine rows (the NEW row and eight saves), five shown from the first, the hand on this game's own "
          f"save, row 1 ({d['count']} rows, top {d['top']}, {len(d['files'])} shown, row {d['file']})")
    seen = {d["file"]}
    for _ in range(12):
        e.press("down", settle=4)
        d = e.data()
        seen.add(d["file"])
        check(d["top"] <= d["file"] < d["top"] + 5, f"6: scrolling: the cursor's row {d['file']} is shown (top {d['top']})")
    check(d["file"] == 8 and d["top"] == 4 and seen == set(range(1, 9)),
          f"6: scrolling: down to the last row, every row visited ({d['file']}, top {d['top']}, {sorted(seen)})")
    for _ in range(12):
        e.press("up", settle=4)
    d = e.data()
    check(d["file"] == 0 and d["top"] == 0, f"6: scrolling: back to the first row ({d['file']}, top {d['top']})")
    e.close()


if __name__ == "__main__":
    sys.exit(main())
