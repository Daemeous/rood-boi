#!/usr/bin/env python3
"""Battle charging skip (settings qol_skip_charging, pc/src/charge_skip.c and
charge_skip.inc): the hold of an action's wind-up before it takes effect
(BATTLE's action state vs_battle_execMode 2: _cameraMode 4, the camera's move to the
caster and the name window, runs as it is; 5 casting and 6 flash are taken
out), the name window kept up past the release, and nothing else changes.

    python3 pc/tests/skip_charging_smoke.py [--card pc/build/test-saves] [--out DIR]

Needs a card whose first save is in the save room (skipped otherwise).
Continues it (fast), warps with enemies to zone 9 room 18 (two enemies that
keep their distance; one comes within Solid Shock's range and waits) and
saves a save state there, then one in zone 48 room 10 (enemies that cast).
Once with the option off and once on (Skip), a game paced at 59.94 Hz like
play (not --fast) resumes the first state, learns Solid Shock, fills MP
(99), maps a defence ability, pins the random numbers (RPC skip_charging
pin: seeded whenever an action ends, so what follows rolls the same however
many vsyncs the wind-up took) and, through the modern menus:

  - casts Solid Shock (Magick > Warlock) on the enemy in range,
  - uses a Cure Root (Items > Misc, the first row) on Ashley,
  - casts a Break Art (the equipped category's first, learned in RAM; the
    enemies healed first, so nothing dies and drops loot),
  - uses another Cure Root with the Information option off,
  - then lets the battle run on.

Each wind-up is stepped in one go from the confirming press, then vsync by
vsync until the action has ended. Checks, per action:
  - off: one wind-up of more than 100 vsyncs, all presented;
  - skip: the camera's move (_cameraMode 4) as off's, as many vsyncs, all
    presented and more than one; the hold after it (5 and 6) at most 32
    vsyncs (8 to 12 seen), none presented; the whole wind-up at most half
    off's vsyncs and wall time (both reported);
  - the view at the release's first vsync (the camera's look-at, position,
    distance and yaw) and the caster's facing are off's (a Break Art's cast
    animation turns the caster 2/4096 while it plays: VIEW_SLACK,
    FACING_SLACK);
  - the name window: off and skip open it once, in the wind-up, with the
    same text, which holds the action's name (vs_main_actions[id].name);
    skipped, it is held past the release and shown there for the setting's
    time (qol_skip_charging_name, 1 s here; NAME_SLACK) unless the action
    ends first; with the Information option off neither shows one;
  - the same outcome at the action's end: the HP, MP and statuses of every
    actor, MP -25 for Solid Shock, the Cure Root's healing and the stack one
    less, the art's HP cost, the event flags 0xB7 / 0xB9, the score data;
  - afterwards clean: BATTLE back in state 1, _cameraMode 0, no effects in
    either list, no name window, vs_effects_actionVariant 0, the object data slots empty,
    vs_gametime_tickspeed back, the free heap off's.
After the battle ran on: every actor's HP, MP, statuses and position the
same. Then the casters' room (who: all, Ashley standing by; unpaced, --fast:
no wall time is checked there, only what happened): the enemies cast
the same spells with the same names shown, their holds skipped and not
presented, their camera moves presented, and every enemy action on Ashley
opens the defence window as off. (Their order may differ
over longer runs: the enemies' own timing counts the vsyncs their wind-ups
took.)

The holds shown first (qol_skip_charging_hold_mine / _enemy): "skip" runs
them at 0 (all skipped: the checks above are today's behaviour); a third
paced run, "hold", shows HOLD_MINE of Ashley's holds and the default
HOLD_ENEMY of the enemies' (who: all), and checks per action that phases 5
and 6 are presented for exactly that many vsyncs from the camera's arrival,
paced (their wall time), the rest skipped and hidden, and the outcome,
release view, name text, flags, score, clean state and heap off's (the name
window held past the release for the setting's time less the hold shown);
the Cure Root with the Information option off runs with HOLD_CLAMP (3 s, RPC only),
longer than its original hold: it runs as off's, all presented, none
skipped. The casters' room runs paced with the default enemy hold too (each
enemy hold presented that long). Then the defence input around an enemy's
action (zone 48 room 10, a defence ability on Circle, unpaced): off and with
the default enemy hold, Circle is pressed PRESS_DELAY vsyncs after each enemy
release; each press is judged the same (its timer from the release, the
window then, its result: before the hit's window it is FAST!, the game's
vs_battle_drawAbilityTimingResult label), and every enemy action's window (its tick from the
release, battleAbilityTargetWindow) is off's.

The camera's move to its end on the display: the display runs behind the
game, so its last pictures are shown while the hold's first steps run
(move_last counts those vsyncs apart from the hold's). The spell, the item,
the Break Art (Ashley's) and an enemy's action are each played twice from
one mark, off and skipped (holds 0), on a simulated display of each rate in
MOVE_HZ, every image kept: up to the move's end skip shows as many images as
off, off's own up to the move's last game frame, and after it, where the
picture made in the hold's first game frame is blended in (the caster's cast
turn is applied at once there), within MOVE_POSE of the move's whole change; the images after its end do not
step back.
--out keeps the logs; --moves runs this part alone, --pics DIR keeps its
images."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

ROOM = (9, 18)
CASTERS = (48, 10)  # Beggars of the Mouthharp: two enemies that cast at Ashley from afar
CASTERS_RUN = 3600  # vsyncs they get
APPROACH = 676  # vsyncs after the warp: an enemy waits within Solid Shock's range
SOLID_SHOCK, CURE_ROOT = 97, 323
ACTION, ACTION_COST, ACTION_UNLOCKED = 52, 3, 13  # vs_action_t
HP, MP, STATUSES = 0x18, 0x1C, 0x948  # vs_battle_actor2 currentHP, currentMP, statuses
MISC = 0xE00  # vs_main_inventory: the misc bag (id u16, count u8, index u8)
SCORE = 0x114  # sizeof vs_main_scoredata_t
FLAGS = ("magicUsed", "breakArtsUsed")  # vs_main_stateFlags members set by vs_battle_startActionPresentation
OBJECT_SLOT = 0x14  # sizeof vs_battle_objectData
ACTOR_POSITION = 0x1C  # D_800F4538_t instance.position (facing at 0x26)
CLOSED = 0x3F
FIELD_MS = 1001 / 60  # one NTSC field
PIN = 4242  # the random number pin's seed
RUN_ON = 1800  # vsyncs the battle runs on after the actions
WIND_UP = 150  # vsyncs stepped at once after the confirming press
PTR = 8 if os.environ.get("ROOD_ARCH") == "64" else 4  # host pointers
FIRST_ART = 0xB8  # Break Arts: 0xB8..0xDF, four per weapon category
ARTS_LEARNED = 0  # vs_main_artsStatus.artsLearned[12]
MAPPED_DEFENSE = 16  # vs_main_settings.mappedDefenseAbilities[4]
INFORMATION = 8  # vs_main_settings.information
ACTION_NAME = 28  # vs_action_t name[24] (the game's encoding, 0xE7 ends it)
NAME_SECONDS = 1.0  # qol_skip_charging_name (the default)
NAME_SLACK = 4  # vsyncs: the hold's end is checked once a game frame
HOLD_MAX = 32  # vsyncs of _cameraMode 5 and 6 a skipped wind-up may run
# The camera's move to the caster takes as long as off's (the same steps, presented) from the same start. The
# later actions start a little apart (the menus' loading waits take what they take, and the actors move
# meanwhile), so the move may differ by a few game frames (the Break Art's: 12 vsyncs, off 8).
MOVE_SLACK = 8
MODES = ("off", "skip", "hold")
MOVE_HZ = (60, 144)  # the simulated displays the camera's move is watched on
MOVE_WHOLE = 4  # vsyncs from the hold's first one whose images blend towards the move's own game frames, to its last
MOVE_LAST = 6  # and those that blend towards the picture made next, with the camera's last step: the vsync after shows it whole
MOVE_KEPT = 90  # vsyncs whose images are kept: past MOVE_LAST in every action here
MOVE_POSE = 0.05  # share of the move's change (mean pixel difference) the images between the two may differ by
HOLD_MINE = 0.5  # qol_skip_charging_hold_mine in the "hold" run (seconds)
HOLD_ENEMY = 0.35  # qol_skip_charging_hold_enemy: the default
HOLD_CLAMP = 3.0  # the hold for the Cure Root with Information off: longer than its original (136 vsyncs; RPC only, past the setting's 1.5 s)
PRESS_DELAY = 2  # vsyncs from an enemy's release to the Circle press
PRESS_RUN = 7200  # vsyncs the press runs get (unpaced)
PACE_SLACK = 0.9  # a shown hold's wall time at least this share of its vsyncs' (paced)
ACTIONS = {"spell": "Solid Shock", "item": "the Cure Root", "art": "the Break Art",
           "quiet": "the Cure Root (Information off)"}


# A Break Art's cast animation turns the caster a little while it plays (0.2 degrees, 2/4096, seen):
# skipped, it does not, so the facing (and with it the camera's aim, 1 unit) may differ that much.
VIEW_SLACK, FACING_SLACK = 2 << 12, 8


def same_view(a, b):
    """The release views [lookAt xyz, position xyz, distance, yaw, facing] alike."""
    return (all(abs(x - y) <= VIEW_SLACK for x, y in zip(a[:6], b[:6])) and a[6:8] == b[6:8]
            and abs((a[8] - b[8] + 2048) % 4096 - 2048) <= FACING_SLACK)


def same_places(a, b):
    """Every actor's position the same, its facing within FACING_SLACK."""
    return all((x is None) == (y is None) and (x is None or (x[:3] == y[:3]
               and abs((x[3] - y[3] + 2048) % 4096 - 2048) <= FACING_SLACK)) for x, y in zip(a, b))


def picture(path):
    raw = pathlib.Path(path).read_bytes()
    magic, size, _, pixels = raw.split(b"\n", 3)
    w, h = map(int, size.split())
    return np.frombuffer(pixels, np.uint8).reshape(h, w, 3).astype(np.int16)


def moves_shown(check, snap, casters_snap, card, env, out, socket, pics=None):
    """The camera's move of each action, off and skipped, as the display shows it (see the docstring)."""
    for hz in MOVE_HZ:
        env = dict(env, ROOD_PRESENT_SIM_HZ=str(hz), ROOD_WINDOW="640x480")
        for scene in ("Ashley", "enemy"):
            r = Run(f"move-{scene}-{hz}", snap if scene == "Ashley" else casters_snap, card, env, out, socket, fast=True)
            try:
                g = r.g
                g.call("graphics", present_rate=0, present_pacing=1)
                if scene == "Ashley":
                    r.prepare()
                else:
                    g.call("skip_charging", mode="off", who="all", pin=PIN, hold_mine=0, hold_enemy=0)
                    r.information(True)
                    g.press("circle", vsyncs=3, settle=30)
                for name in ("spell", "item", "art") if scene == "Ashley" else ("enemy",):
                    what = ACTIONS.get(name, "an enemy's action")
                    if name == "spell":
                        r.spell_menu()
                    elif name == "item":
                        r.item_menu()
                    elif name == "art":
                        r.heal_enemies()
                        r.art_menu(r.learn_art()[0])
                    if name == "enemy":
                        r.enemy_mark()
                    else:
                        r.confirm_mark(what)
                    seen = {}
                    for setting in ("off", "skip"):
                        folder = (pathlib.Path(pics) if pics else out / "pics") / f"{hz}-{name}-{setting}"
                        seen[setting] = r.move_images(setting, name != "enemy", folder, round(MOVE_KEPT * hz / 60))
                        if not pics:
                            shutil.rmtree(folder)
                    (off, counts, _, off_done), (skip, skip_counts, stats, skip_done) = seen["off"], seen["skip"]
                    change = lambda a, b: float(np.abs(a - b).mean())  # noqa: E731
                    whole = change(off[counts[0] - 1], off[counts[2] - 1])
                    parts = [change(a, b) for a, b in zip(off[:counts[2]], skip)]
                    alike = next((i for i, x in enumerate(parts) if x), len(parts))
                    print(f"  {hz} Hz, {name}: images before the hold, to the move's last frame, to its end, a vsync on: off {counts}, "
                          f"skip {skip_counts}; the last pictures change {whole:.2f}; differ from off's from image {alike} on: "
                          f"{[round(x, 2) for x in parts[alike:]]}; wind-up {off_done['vsyncs']} vsyncs off, "
                          f"{skip_done['vsyncs']} skip; hold vsyncs showing the move {stats.get('move_last')}")
                    check(whole > 1.0, f"{hz} Hz: off, the last pictures of {what}'s camera move move ({whole:.2f})")
                    if not check(skip_counts == counts and alike >= counts[1],
                                 f"{hz} Hz: skip shows the images of {what}'s camera move off shows, to its last frame: "
                                 f"{skip_counts} images (off {counts}), the first {alike} the same ({counts[1]} to that frame)"):
                        continue
                    check(max(parts) <= MOVE_POSE * whole,
                          f"{hz} Hz: and to the camera's last step: at most {max(parts):.2f} from off's "
                          f"(<= {MOVE_POSE * whole:.2f})")
                    # (the release may slow the game there, and the next picture take longer than the one before)
                    end, before = skip[counts[2] - 1], skip[counts[1] - 1]
                    on = [(change(x, end), change(x, before)) for x in skip[counts[2]:]]
                    check(on and all(a < b for a, b in on),
                          f"{hz} Hz: and then stays there or goes on, never back: from its end, from the move's last frame: "
                          f"{[(round(a, 2), round(b, 2)) for a, b in on]}")
            finally:
                r.close()


class Run:
    """One paced game resumed from the room's save state, the option off or on."""

    def __init__(self, mode, snap, card, env, out, socket, fast=False, window=False):
        self.mode = mode
        self.setting = "off" if mode.endswith("off") else "skip"
        # (the holds shown first: none in "skip", today's behaviour)
        self.holds = {"hold_mine": HOLD_MINE if "hold" in mode else 0.0,
                      "hold_enemy": HOLD_ENEMY if "hold" in mode else 0.0}
        self.g = Game.launch(card=str(card), log=out / f"{mode}.log", extra_env=env, socket_path=socket,
                             snapshot=snap, fast=fast, window=window)

    def close(self):
        self.g.close()

    def word(self, name):
        return int.from_bytes(self.g.data(name), "little")  # (the whole object: up to a word)

    def u8(self, name):
        return self.g.data(name, 1)[0]

    def actor2(self, slot):
        """The path of the stats record of the actor in `slot`, or None."""
        return f"vs_battle_actors[{slot}]->stats" if self.g.value(f"vs_battle_actors[{slot}]") else None

    def stats(self, slot):
        """(HP, MP, statuses) of the actor in slot `slot`, or None."""
        a2 = self.actor2(slot)
        if not a2:
            return None
        return self.g.value(a2 + ".currentHP"), self.g.value(a2 + ".currentMP"), self.g.value(a2 + ".statuses")

    def actors(self):
        return [self.stats(i) for i in range(16)]

    def positions(self):
        """Every actor's position (x, y, z) and facing (vs_actors_actorRecords[i]->instance), or None."""
        out = []
        for i in range(17):
            actor = self.g.value(f"vs_actors_actorRecords[{i}]")
            out.append(struct.unpack("<3h4xh", self.g.data(f"vs_actors_actorRecords[{i}]->instance.position", 12)) if actor else None)
        return out

    def mode_now(self):
        return self.u8("vs_battle_execMode"), self.u8("vs_battle_menuState")

    def camera_mode(self):
        return self.u8("_cameraMode")

    def misc(self, item):
        raw = self.g.data("vs_main_inventory.misc[0].id", 64 * 4)
        return sum(raw[k * 4 + 2] for k in range(64) if struct.unpack_from("<H", raw, k * 4)[0] == item)

    def flags(self):
        return tuple(self.g.value(f"vs_main_stateFlags.{f}") for f in FLAGS)

    def heap_free(self):
        return self.g.heap_free()

    def clean(self):
        """What a finished action leaves (each should be its idle value)."""
        slots = self.g.data("vs_battle_objectDataSlots", 16 * OBJECT_SLOT)
        return {"state": self.u8("vs_battle_execMode"), "camera": self.camera_mode(),
                "effects": self.g.value("vs_effects_primaryInstances"), "background": self.g.value("vs_effects_secondaryInstances"),
                "name window": self.g.value("vs_menu_sceneNotificationBuffer"), "vs_effects_actionVariant": self.word("vs_effects_actionVariant"),
                "object slots": [slots[i * OBJECT_SLOT] for i in range(16) if slots[i * OBJECT_SLOT]],
                "tickspeed": self.word("vs_gametime_tickspeed")}

    def ui(self):
        return self.g.call("ui_menu")

    def information(self, on):
        self.g.store("vs_main_settings.information", 1 if on else 0)

    def action_name(self, action):
        """vs_main_actions[action].name to its terminator, hex."""
        raw = self.g.data(f"vs_main_actions[{action}].name", 24)
        return raw.split(b"\xe7")[0].hex()

    def wait(self, pred, limit, what, step=2):
        for n in range(0, limit + 1, step):
            if pred():
                return n
            self.g.run(step)
        raise TimeoutError(f"{self.mode}: {what}: not after {limit} vsyncs (mode {self.mode_now()})")

    def prepare(self):
        g = self.g
        g.call("ui_menu", modern=True)
        g.call("skip_charging", mode=self.setting, who="mine", pin=PIN, name=NAME_SECONDS, **self.holds)
        self.information(True)
        g.store(f"vs_main_actions[{SOLID_SHOCK}].unlocked", 1)
        a2 = self.actor2(0)
        g.store_data(a2 + ".currentMP", struct.pack("<hh", 99, 99))  # (currentMP, maxMP)
        for f in FLAGS:
            g.store(f"vs_main_stateFlags.{f}", 0)
        self.map_defense()
        g.run(2)

    def shell(self, tab):
        g = self.g
        for _ in range(6):
            if self.ui().get("visible") and self.mode_now()[1] == 0:
                break
            g.press("triangle", vsyncs=3, settle=4)
            try:
                self.wait(lambda: self.ui().get("visible") and self.mode_now()[1] == 0, 120, "")
            except TimeoutError:
                pass
            g.run(6)
        for _ in range(8):
            if self.ui().get("tab") == tab:
                return
            g.press("r1", vsyncs=3, settle=4)
        raise TimeoutError(f"{self.mode}: the {tab} tab")

    def map_defense(self):
        """A defence ability on Circle (learned), so enemy actions on Ashley open its window."""
        g = self.g
        defense = g.value("vs_battle_defenseAbilityOffsets[0]")
        g.store(f"vs_main_actions[{defense}].unlocked", 1)
        g.store("vs_main_settings.mappedDefenseAbilities[0]", defense)

    def ab(self):
        return self.ui().get("abilities") or {}

    def press_after_releases(self, total):
        """Run `total` vsyncs; PRESS_DELAY vsyncs after each enemy's release (its _cameraMode 7), Circle.
        Returns skip_charging's counters (presses: each chain / defence attempt)."""
        g, v, releases = self.g, 0, 0
        while v < total:
            g.run(2)
            v += 2
            if self.u8("vs_battle_execMode") != 2 or self.camera_mode() not in (4, 5, 6):
                continue
            st = g.call("skip_charging")  # (a wind-up: an enemy's spell or art)
            if not st["charging"] or st["actor"] in (0, -1):
                continue
            for _ in range(600):  # vsync by vsync to the release
                g.run(1)
                v += 1
                if self.u8("vs_battle_execMode") != 2 or self.camera_mode() not in (4, 5, 6):
                    break
            if self.u8("vs_battle_execMode") == 2 and self.camera_mode() == 7:
                g.run(PRESS_DELAY)
                g.call("input", buttons=["circle"], vsyncs=3)
                g.run(3)
                v += PRESS_DELAY + 3
                releases += 1
            for _ in range(900):  # to the action's end
                if self.u8("vs_battle_execMode") != 2:
                    break
                g.run(2)
                v += 2
        stats = g.call("skip_charging")
        stats["releases"] = releases
        return stats

    def shell_close(self):
        g = self.g
        for _ in range(6):
            if self.mode_now()[1] == CLOSED and not self.ui().get("visible"):
                return
            g.press("triangle", vsyncs=3, settle=4)
            try:
                self.wait(lambda: self.mode_now()[1] == CLOSED and not self.ui().get("visible"), 200, "", step=4)
            except TimeoutError:
                pass
        raise TimeoutError(f"{self.mode}: the shell did not close")

    def learn_art(self):
        """The equipped category's first Break Art learned (the unlocked bit, artsLearned); returns
        (its id, its HP cost). The weapon drawn."""
        g = self.g
        self.shell("abilities")
        cat = self.ab()["equipped_category"]
        drawn = self.ab().get("weapon_drawn")
        self.shell_close()  # (the menu's commands are set when it opens)
        art = FIRST_ART + (cat - 1) * 4
        g.store(f"vs_main_actions[{art}].unlocked", 1)
        g.store(f"vs_main_artsStatus.artsLearned[{cat % 10}]", 1)
        if not drawn:
            g.press("circle", vsyncs=3, settle=60)  # draw the weapon (in the field)
        return art, struct.unpack("b", g.data(f"vs_main_actions[{art}].cost", 1))[0]

    def art_menu(self, art):
        """Abilities > Break Arts, the art focused (row 0)."""
        g = self.g
        self.shell("abilities")
        for _ in range(4):
            if self.ab().get("sub") == "arts":
                break
            g.press("r2", vsyncs=3, settle=4)
        if self.ab()["mode"] != "arts":
            g.press("circle", vsyncs=3, settle=4)
            self.wait(lambda: self.ab()["mode"] == "arts", 20, "the arts")
        def first():
            ab = self.ab()
            return ab["categories"][ab["category"] - 1]["arts"][0]
        try:  # ("Loading..." while MAINMENU is not resident yet)
            self.wait(lambda: first()["usable"], 240, "", step=4)
        except TimeoutError:
            pass
        x = first()
        if x["id"] != art or not x["usable"]:
            raise RuntimeError(f"{self.mode}: the art {x['id']} ({art}) is not usable: '{x['reason']}'")

    def spell_menu(self):
        """Magick > Warlock, Solid Shock focused."""
        self.shell("magick")
        for _ in range(6):
            if self.ui()["magick"].get("sub") == "warlock":
                break
            self.g.press("r2", vsyncs=3, settle=4)
        spells = next(s["spells"] for s in self.ui()["magick"]["schools"] if s.get("id") == "warlock")
        row = next(i for i, x in enumerate(spells) if x["id"] == SOLID_SHOCK)
        for _ in range(24):
            if self.ui()["magick"]["cursor"] == row:
                break
            self.g.press("down", vsyncs=3, settle=4)

    def item_menu(self):
        """Items > Misc, the first row (a Cure Root stack), its Use focused."""
        self.shell("items")
        for _ in range(8):
            if self.ui().get("items", {}).get("category") == "misc":
                break
            self.g.press("r2", vsyncs=3, settle=4)
        self.g.press("circle", vsyncs=3, settle=4)
        for _ in range(10):
            m = self.ui()["items"]
            if m.get("mode") == "actions" and m["actions"][m["action"]]["id"] == "use":
                break
            self.g.press("down", vsyncs=3, settle=4)

    def heal_enemies(self):
        for slot in range(1, 16):
            a2 = self.actor2(slot)
            if a2:
                self.g.store(a2 + ".currentHP", self.g.value(a2 + ".maxHP"))  # currentHP = maxHP

    def confirm_mark(self, what):
        """Circle on the focused row; a mark at the vsync from which one more Circle confirms the target."""
        g = self.g
        g.press("circle", vsyncs=3, settle=1)
        self.wait(lambda: self.mode_now() == (2, CLOSED), 300, f"{what}: the target")
        g.run(20)
        for _ in range(6):  # (the target cursor takes presses once it is up)
            g.mark()
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(4)
            if self.camera_mode() not in (1, 3):
                return
            g.run(36)
        raise TimeoutError(f"{self.mode}: {what}: not confirmed")

    def enemy_mark(self):
        """A mark a little before an enemy's wind-up."""
        for _ in range(CASTERS_RUN // 20):
            if self.u8("vs_battle_execMode") == 1:
                self.g.mark()
            for _ in range(10):
                self.g.run(2)
                st = self.g.call("skip_charging")
                if st["charging"] and st["actor"] not in (0, -1):
                    return
        raise TimeoutError(f"{self.mode}: no enemy wind-up")

    def move_images(self, setting, press, folder, kept):
        """The action from the mark, `setting` off or skip: every image presented up to the vsync after the hold's
        first MOVE_LAST, how many of them came before the hold, by its MOVE_WHOLE, by its MOVE_LAST and by the vsync
        after, and skip_charging's counters."""
        g = self.g
        g.rewind()
        g.call("skip_charging", mode=setting, who="all", pin=PIN, reset=True, hold_mine=0, hold_enemy=0)
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        presents = lambda: g.call("present_stats")["presents"]  # noqa: E731
        g.run(8)  # (the first images after a rewind still show what was on the display before it)
        first = presents()
        g.call("present_dump", path=str(folder / "i"), count=kept)
        if press:
            g.call("input", buttons=["circle"], vsyncs=3)
        self.wait(lambda: self.camera_mode() == 5, 200, "the hold", step=1)
        # (paused at the hold's first vsync, itself not presented yet)
        counts = [presents() - first]
        g.run(MOVE_WHOLE)
        counts.append(presents() - first)
        g.run(MOVE_LAST - MOVE_WHOLE)
        counts.append(presents() - first)
        g.run(1)
        counts.append(presents() - first)
        stats = g.call("skip_charging")
        self.wait(lambda: self.mode_now()[0] == 1, 1500, "back in the field", step=2)
        done = g.call("skip_charging")
        paths = [folder / f"i.{i:04d}.ppm" for i in range(kept)]
        for _ in range(200):  # (an image is written when its frame's slot comes round)
            if all(x.exists() for x in paths):
                break
            g.run(2)
        if counts[3] > kept or not paths[-1].exists():
            raise RuntimeError(f"{self.mode}: {counts[2]} images past the move's end, {kept} kept")
        return [picture(x) for x in paths[:counts[3]]], counts, stats, done

    def act(self, what):
        """Circle on the focused row, then on the target; step the action through in one go. Returns
        the wind-up's counters, the actors before and after, and the score data after."""
        g = self.g
        g.press("circle", vsyncs=3, settle=1)
        self.wait(lambda: self.mode_now() == (2, CLOSED), 300, f"{what}: the target")
        g.run(20)
        before = self.actors()
        g.call("skip_charging", reset=True)
        for _ in range(6):  # the target cursor takes presses once it is up
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(4)
            if self.camera_mode() not in (1, 3):
                break
            g.run(36)
        # The wind-up in one step (its wall time would include the RPC's pauses between steps): a
        # skipped one is over by then. Then vsync by vsync until the action has ended (BATTLE's state
        # back to 1): the outcome as it is then (HP and MP regenerate in the field after).
        g.run(WIND_UP)
        n = self.wait(lambda: self.mode_now()[0] == 1, 1500, f"{what}: back in the field", step=1)
        g.run(2)  # (a name window held to the action's end closes in the next game frame)
        stats = g.call("skip_charging")
        return {"stats": stats, "end": WIND_UP + n, "before": before, "after": self.actors(), "flags": self.flags(),
                "score": self.g.data("vs_main_scoredata", SCORE), "clean": self.clean(),
                "heap": self.heap_free()}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the logs here")
    parser.add_argument("--moves", action="store_true", help="only the camera's moves as the display shows them")
    parser.add_argument("--pics", help="keep the camera moves' images here (game imagery: not in git)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "skip_charging").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(lights), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_GI": "0",}
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    if not os.environ.get("ROOD_OUT"):  # Continue reads the card only with ROOD_OUT set (run.py sets it)
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-charge-{os.getpid()}.sock"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    # The room's save state, made fast.
    snap = out / "room.snap"
    casters_snap = out / "casters.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env, socket_path=socket)
    try:
        if (g.state()["zone"], g.state()["room"]) != (9, 17):
            print(f"FAIL: not in the save room after Continue: {g.state()}")
            return 1
        reply = g.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(APPROACH)
        st = g.state()
        if not check(reply["ok"] and (st["zone"], st["room"]) == ROOM, f"warped to zone {ROOM[0]} room {ROOM[1]}"):
            return 1
        g.call("snapshot", action="save", path=str(snap))
        # The casters' room's save state.
        reply = g.call("room_goto", zone=CASTERS[0], room=CASTERS[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(30)
        st = g.state()
        if not check(reply["ok"] and (st["zone"], st["room"]) == CASTERS,
                     f"warped to zone {CASTERS[0]} room {CASTERS[1]} (casters)"):
            return 1
        g.call("snapshot", action="save", path=str(casters_snap))
    finally:
        g.close()

    moves_shown(check, snap, casters_snap, card, env, out, socket, args.pics)
    if args.moves:
        print("FAIL" if failures else "PASS")
        return 1 if failures else 0

    results = {}
    for mode in MODES:
        r = Run(mode, snap, card, env, out, socket)
        try:
            r.prepare()
            cost = struct.unpack("b", r.g.data("vs_main_actions[97].cost", 1))[0]
            r.spell_menu()
            spell = r.act("Solid Shock")
            spell["name"] = r.action_name(SOLID_SHOCK)
            roots = r.misc(CURE_ROOT)
            r.item_menu()
            item = r.act("Cure Root")
            item["roots"] = (roots, r.misc(CURE_ROOT))
            item["name"] = r.action_name(item["stats"]["action"])  # (an item's action: 0xE0 on, its name the use's)
            # A Break Art (the equipped category's first, learned in RAM) on the enemy in range.
            # (The enemies healed first: a kill would drop loot, whose window waits for input.)
            r.heal_enemies()
            art_id, art_cost = r.learn_art()
            r.art_menu(art_id)
            art = r.act("the Break Art")
            art["id"], art["cost"] = art_id, art_cost
            art["name"] = r.action_name(art_id)
            # Another Cure Root, the Information option off: no name window. (Held: a hold longer
            # than its original's, which runs as off's.)
            r.information(False)
            if mode == "hold":
                r.g.call("skip_charging", hold_mine=HOLD_CLAMP)
            r.item_menu()
            quiet = r.act("Cure Root, Information off")
            quiet["name"] = None
            r.information(True)
            r.g.call("skip_charging", **r.holds)
            # The enemies' actions skipped too from here (who: all).
            r.g.call("skip_charging", who="all")
            # The battle runs on: the enemies act.
            r.g.call("skip_charging", reset=True)
            r.g.run(RUN_ON)
            later = {"actors": r.actors(), "stats": r.g.call("skip_charging"), "positions": r.positions()}
            results[mode] = {"cost": cost, "spell": spell, "item": item, "art": art, "quiet": quiet, "later": later}
            log = pathlib.Path(r.g.log).read_text(errors="replace")
            check("[UNIMPLEMENTED]" not in log and "[crash]" not in log, f"{mode}: no crash")
        finally:
            r.close()

    off, skip, held = results["off"], results["skip"], results["hold"]
    for mode in MODES:
        x = results[mode]
        for name in ACTIONS:
            s, before, after = x[name]["stats"], x[name]["before"], x[name]["after"]
            print(f"  {mode:4} {name:5}: {s['vsyncs']} wind-up vsyncs (phases {s['phases']}, presented "
                  f"{s['phases_presented']}) in {s['ms']:.1f} ms, {s['presented']} presented, {s['hidden_vsyncs']} "
                  f"hidden; release view {s['release']}; name window {s['name']}; "
                  f"Ashley {before[0]} -> {after[0]}, enemies {[before[i] for i in (2, 3)]} -> "
                  f"{[after[i] for i in (2, 3)]}; clean {x[name]['clean']}, heap {x[name]['heap']}; "
                  f"action over {x[name]['end']} vsyncs after the confirm" + chr(10) + f"      trace {s['trace']}")
    for name, what in ACTIONS.items():
        o, s = off[name], skip[name]
        so, ss = o["stats"], s["stats"]
        check(so["sequences"] == 1 and so["vsyncs"] > 100 and so["presented"] == so["vsyncs"],
              f"off: {what} winds up once ({so['sequences']}) for {so['vsyncs']} vsyncs (> 100), "
              f"{so['presented']} presented")
        move, hold = ss["phases"][0], ss["phases"][1] + ss["phases"][2]
        check(ss["sequences"] == 1 and abs(move - so["phases"][0]) <= MOVE_SLACK and ss["phases_presented"][0] == move > 1,
              f"skip: {what}'s camera move runs as off's: {move} vsyncs (off {so['phases'][0]}, within {MOVE_SLACK}), "
              f"{ss['phases_presented'][0]} presented")
        check(ss["skipped"] == hold <= HOLD_MAX and sum(ss["phases_presented"][1:]) == 0,
              f"skip: {what}'s hold skipped: {hold} vsyncs (<= {HOLD_MAX}; off {sum(so['phases'][1:])}), "
              f"{sum(ss['phases_presented'][1:])} presented")
        check(ss["move_last"] == min(hold, MOVE_LAST + 1),
              f"skip: {what}'s camera move is shown to its end over the hold's first {ss['move_last']} vsyncs "
              f"(of {hold}; {MOVE_LAST + 1} show it)")
        print(f"  {what}: wind-up off {so['vsyncs']} vsyncs / {so['ms']:.0f} ms, skip {ss['vsyncs']} vsyncs / "
              f"{ss['ms']:.0f} ms ({100 * (1 - ss['ms'] / so['ms']):.0f}% of the time saved)")
        check(2 * ss["vsyncs"] <= so["vsyncs"] and 2 * ss["ms"] <= so["ms"],
              f"skip: {what}'s wind-up takes at most half off's: {ss['vsyncs']} vsyncs (off {so['vsyncs']}), "
              f"{ss['ms']:.0f} ms (off {so['ms']:.0f})")
        # The name window: the game's own, in the wind-up; skipped, held past the release.
        for mode, x in (("off", o), ("skip", s)):
            names = [e.split(":") for e in x["stats"]["name"]["names"].split()]
            if x["name"] is None:
                check(not names and x["stats"]["name"]["vsyncs"] == 0,
                      f"{mode}: no name window for {what} ({x['stats']['name']})")
            else:
                action = int(names[0][0]) if names else -1
                check(len(names) == 1 and action == x["stats"]["action"] and x["name"] in names[0][1],
                      f"{mode}: {what}'s name window opened once in its wind-up (action {action}, "
                      f"{x['stats']['action']}) holding its name {x['name']}: {x['stats']['name']['names']}")
        if o["name"] is not None:
            n, want = ss["name"], round(NAME_SECONDS * 60)
            check(ss["name"]["names"] == so["name"]["names"],
                  f"skip: {what}'s name window text is off's ({so['name']['names']})")
            # Shown the setting's time past the release, unless the action ended before (then it closes).
            end = ss["release_vsyncs"]
            check(n["held"] == 1 and n["up"] == 0
                  and (want - NAME_SLACK <= n["after"] <= want + NAME_SLACK or abs(n["after"] - end) <= 2 * NAME_SLACK),
                  f"skip: {what}'s name window held past the release and shown there {n['after']} vsyncs "
                  f"({NAME_SECONDS} s = {want}; the action over {end} vsyncs after the release), closed after")
        check(ss["releases"] == 1 and same_view(ss["release"], so["release"]),
              f"skip: the view and the caster's facing at {what}'s release are off's: {ss['release']} "
              f"(off {so['release']}; look-at and position within {VIEW_SLACK >> 12}, facing within {FACING_SLACK})")
        check(s["before"] == o["before"] and s["after"] == o["after"],
              f"skip: {what}'s outcome is off's (HP, MP and statuses of every actor before and after)")
        check(s["flags"] == o["flags"] and s["score"] == o["score"],
              f"skip: the event flags 0xB7/0xB9 {s['flags']} (off {o['flags']}) and the score data are off's")
        idle = {"state": 1, "camera": 0, "effects": 0, "background": 0, "name window": 0, "vs_effects_actionVariant": 0,
                "object slots": []}
        for mode, x in (("off", o), ("skip", s)):
            c = x["clean"]
            check(all(c[k] == v for k, v in idle.items()) and c["tickspeed"] == o["clean"]["tickspeed"],
                  f"{mode}: clean after {what}: {c}")
        check(s["heap"] == o["heap"], f"skip: free heap after {what} {s['heap']} (off {o['heap']})")
    # The holds shown first ("hold": Ashley's HOLD_MINE, the quiet Cure Root's HOLD_CLAMP).
    for name, what in ACTIONS.items():
        o, h = off[name], held[name]
        so, sh = o["stats"], h["stats"]
        want = round((HOLD_CLAMP if name == "quiet" else HOLD_MINE) * 60)
        original = sum(so["phases"][1:])  # off's hold, vsyncs
        shown = sum(sh["phases_presented"][1:])
        hold = sum(sh["phases"][1:])
        ms = sum(sh["phases_ms"][1:])
        print(f"  hold {name:5}: {sh['vsyncs']} wind-up vsyncs (phases {sh['phases']}, presented "
              f"{sh['phases_presented']}, ms {sh['phases_ms']}), {sh['skipped']} skipped; off's hold {original}; "
              f"name window {sh['name']}" + chr(10) + f"      trace {sh['trace']}")
        check(sh["sequences"] == 1 and abs(sh["phases"][0] - so["phases"][0]) <= MOVE_SLACK
              and sh["phases_presented"][0] == sh["phases"][0],
              f"hold: {what}'s camera move runs as off's: {sh['phases'][0]} vsyncs (off {so['phases'][0]}), presented")
        if original > want:
            # (the rest: the hold's own skip, then the magic circle's fade, cued once it has built:
            # phase 6 runs as off's, hidden)
            check(abs(shown - want) <= 1 and sh["skipped"] == hold - shown
                  and 0 < sh["skipped"] <= HOLD_MAX + so["phases"][2] and hold - shown - sh["phases"][2] <= HOLD_MAX,
                  f"hold: {what}'s hold shown for {shown} vsyncs ({want} set; off's {original}), then the rest "
                  f"skipped: {sh['skipped']} vsyncs, hidden ({sh['phases'][2]} of them the circle's fade, off "
                  f"{so['phases'][2]})")
        else:
            check(sh["skipped"] == 0 and shown == hold and abs(hold - original) <= MOVE_SLACK,
                  f"hold: {what}'s hold set longer ({want} vsyncs) than its original ({original}): it runs as off's, "
                  f"{hold} vsyncs, {shown} presented, {sh['skipped']} skipped")
        check(ms >= PACE_SLACK * shown * FIELD_MS,
              f"hold: {what}'s shown hold is paced: {ms:.0f} ms for {shown} vsyncs ({shown * FIELD_MS:.0f} ms)")
        if o["name"] is not None:
            n, after = sh["name"], round(NAME_SECONDS * 60) - min(want, original)
            end = sh["release_vsyncs"]
            check(sh["name"]["names"] == so["name"]["names"] and n["held"] == 1 and n["up"] == 0
                  and (after - NAME_SLACK <= n["after"] <= after + NAME_SLACK or abs(n["after"] - end) <= 2 * NAME_SLACK),
                  f"hold: {what}'s name window off's ({so['name']['names']}), held past the release {n['after']} "
                  f"vsyncs ({NAME_SECONDS} s less the {want} shown = {after}), closed after")
        check(sh["releases"] == 1 and same_view(sh["release"], so["release"]),
              f"hold: the view and the caster's facing at {what}'s release are off's: {sh['release']} (off {so['release']})")
        check(h["before"] == o["before"] and h["after"] == o["after"] and h["flags"] == o["flags"]
              and h["score"] == o["score"] and h["heap"] == o["heap"]
              and all(h["clean"][k] == o["clean"][k] for k in o["clean"]),
              f"hold: {what}'s outcome is off's (every actor before and after, the flags, score, clean state, heap)")
    check(held["item"]["roots"] == off["item"]["roots"], f"hold: Cure Roots {held['item']['roots']} (off {off['item']['roots']})")
    _, before, after = None, off["spell"]["before"], off["spell"]["after"]
    # (MP regenerates over the action and the walk back: up to one point a second or so.)
    check(before[0][1] - off["cost"] <= after[0][1] <= before[0][1] - off["cost"] + 15,
          f"off: Solid Shock spent its MP: {before[0][1]} -> {after[0][1]} (cost {off['cost']}, then regenerating)")
    check(any(b and a and a[0] < b[0] for b, a in zip(before[1:], after[1:])),
          f"off: Solid Shock damaged an enemy: {before[1:5]} -> {after[1:5]}")
    before, after, roots = off["item"]["before"], off["item"]["after"], off["item"]["roots"]
    check(after[0][0] > before[0][0] and roots[1] == roots[0] - 1,
          f"off: the Cure Root healed Ashley ({before[0][0]} -> {after[0][0]}) and was used ({roots[0]} -> {roots[1]})")
    check(skip["item"]["roots"] == roots, f"skip: Cure Roots {skip['item']['roots']} (off {roots})")
    check(off["spell"]["flags"][0] == 1, f"off: Solid Shock set the event flag 0xB7 ({off['spell']['flags']})")
    before, after = off["art"]["before"], off["art"]["after"]
    check(after[0][0] == before[0][0] - off["art"]["cost"] and skip["art"]["id"] == off["art"]["id"],
          f"off: the Break Art {off['art']['id']} cost its HP: {before[0][0]} -> {after[0][0]} "
          f"(cost {off['art']['cost']})")
    lo, ls, lh = off["later"], skip["later"], held["later"]
    for mode, x in (("off", lo), ("skip", ls), ("hold", lh)):
        print(f"  {mode:4} later: {x['stats']['sequences']} wind-ups (the last by actor {x['stats']['actor']}, "
              f"action {x['stats']['action']}), {x['stats']['skipped']} vsyncs skipped, "
              f"{x['stats']['presented']} presented; actions (actor:action:wound up:window) {x['stats']['ended']}")
    acts = [e.split(":") for e in ls["stats"]["ended"].split()]
    enemy = [e for e in acts if e[0] != "0" and e[2] == "1"]
    check(ls["stats"]["ended"] == lo["stats"]["ended"],
          f"skip (who: all): over {RUN_ON} vsyncs the same actions by the same actors, with the same chain / "
          f"defence windows opened, as off ({len(acts)} actions, {len(enemy)} enemy wind-ups)")
    windows = [e for e in enemy if e[3] == "1"]
    print(f"  enemy wind-ups with a defence window: {len(windows)} of {len(enemy)}")
    if enemy:
        check(ls["stats"]["presented"] == 0 and ls["stats"]["skipped"] == ls["stats"]["vsyncs"],
              f"skip (who: all): the enemies' wind-ups skipped ({ls['stats']['skipped']} of "
              f"{ls['stats']['vsyncs']} vsyncs), none presented ({ls['stats']['presented']})")
    check(ls["actors"] == lo["actors"] and same_places(ls["positions"], lo["positions"]),
          f"skip: {RUN_ON} vsyncs on, every actor's HP, MP, statuses and position are off's"
          + ("" if ls["actors"] == lo["actors"] else f"\n      off  {lo['actors'][:5]}\n      skip {ls['actors'][:5]}")
          + ("" if same_places(ls["positions"], lo["positions"]) else f"\n      off  {lo['positions']}\n      skip {ls['positions']}"))
    # The enemies' holds shown first (who: all, the default HOLD_ENEMY) as the battle ran on.
    enemy_hold = round(HOLD_ENEMY * 60)
    acts = [e.split(":") for e in lh["stats"]["ended"].split()]
    check(lh["stats"]["ended"] == lo["stats"]["ended"] and lh["actors"] == lo["actors"]
          and same_places(lh["positions"], lo["positions"]),
          f"hold (who: all): over {RUN_ON} vsyncs the same actions, windows (where they open) and outcome as off "
          f"({len(acts)} actions)")
    if any(e[0] != "0" and e[2] == "1" for e in acts):
        n = lh["stats"]["sequences"]
        check(abs(sum(lh["stats"]["phases_presented"][1:]) - enemy_hold * n) <= n
              and sum(lh["stats"]["phases_ms"][1:]) >= PACE_SLACK * enemy_hold * n * FIELD_MS,
              f"hold (who: all): the enemies' {n} holds shown {enemy_hold} vsyncs each, paced: "
              f"{lh['stats']['phases_presented']} in {lh['stats']['phases_ms']} ms")
    # The enemies' wind-ups (who: all), in the casters' room with Ashley standing by.
    casters = {}
    for mode in MODES:
        # ("hold" paced, its holds' wall time checked)
        r = Run(f"casters-{mode}", casters_snap, card, env, out, socket, fast=mode != "hold")
        try:
            g = r.g
            g.call("skip_charging", mode=r.setting, who="all", pin=PIN, reset=True, name=NAME_SECONDS, **r.holds)
            r.information(True)
            r.map_defense()
            g.press("circle", vsyncs=3, settle=30)  # the weapon drawn: they come
            g.run(CASTERS_RUN)
            casters[mode] = g.call("skip_charging")
            casters[mode]["action_names"] = {
                e.split(":")[0]: r.action_name(int(e.split(":")[0]))
                for e in casters[mode]["name"]["names"].split() if int(e.split(":")[0]) >= 0}
            log = pathlib.Path(g.log).read_text(errors="replace")
            check("[UNIMPLEMENTED]" not in log and "[crash]" not in log, f"casters, {mode}: no crash")
        finally:
            r.close()
    co, cs, ch = casters["off"], casters["skip"], casters["hold"]
    for mode, x in (("off", co), ("skip", cs), ("hold", ch)):
        print(f"  casters {mode:4}: {x['sequences']} wind-ups, {x['vsyncs']} vsyncs ({x['skipped']} skipped, "
              f"{x['presented']} presented, {x['ms']:.0f} ms); actions (actor:action:wound up:window) {x['ended']}"
              + chr(10) + f"      phases {x['phases']} presented {x['phases_presented']}; name windows {x['name']}")
    acts = {m: [e.split(":") for e in x["ended"].split()] for m, x in casters.items()}
    spells = {m: sorted(e[1] for e in a if e[0] != "0" and e[2] == "1") for m, a in acts.items()}
    check(spells["off"] and spells["skip"] == spells["off"],
          f"casters: the enemies cast the same {len(spells['off'])} spells / arts in {CASTERS_RUN} vsyncs "
          f"(skip {spells['skip']}, off {spells['off']}; their order may differ: see the docstring)")
    hold = cs["phases"][1] + cs["phases"][2]
    check(cs["sequences"] > 0 and cs["skipped"] == hold and sum(cs["phases_presented"][1:]) == 0
          and hold <= 16 * cs["sequences"],
          f"skip: the enemies' {cs['sequences']} holds skipped ({cs['skipped']} of {hold} vsyncs, <= 16 each), "
          f"none presented ({sum(cs['phases_presented'][1:])})")
    check(cs["phases_presented"][0] == cs["phases"][0] >= 4 * cs["sequences"]
          and abs(cs["phases"][0] / cs["sequences"] - co["phases"][0] / co["sequences"]) <= 2,
          f"skip: the enemies' camera moves presented ({cs['phases_presented'][0]} of {cs['phases'][0]} vsyncs, "
          f"{cs['phases'][0] / cs['sequences']:.1f} each; off {co['phases'][0] / co['sequences']:.1f})")
    names = {m: sorted(e.split(":")[1] for e in x["name"]["names"].split() if not e.startswith("-"))
             for m, x in casters.items()}
    check(names["off"] and names["skip"] == names["off"] and len(names["skip"]) == cs["sequences"]
          and cs["name"]["held"]
          and all(x["action_names"][e.split(":")[0]] in e.split(":")[1]
                  for x in casters.values() for e in x["name"]["names"].split() if not e.startswith("-")),
          f"casters: the enemies' spells and arts show their names as off ({len(names['skip'])} name windows, "
          f"{cs['name']['opens']} opened for {cs['sequences']} wind-ups, held past the release: {cs['name']['held']})")
    check(all(e[3] == "1" for m in MODES for e in acts[m] if e[0] != "0"),
          "casters: every enemy action on Ashley opened the defence window, off, skip and hold")
    # Each enemy hold shown HOLD_ENEMY first (their originals hold longer: the name window's 2 s), paced.
    n, shown = ch["sequences"], sum(ch["phases_presented"][1:])
    check(n > 0 and spells["hold"] == spells["off"] and abs(shown - enemy_hold * n) <= n
          and ch["skipped"] == sum(ch["phases"][1:]) - shown
          and sum(ch["phases_ms"][1:]) >= PACE_SLACK * shown * FIELD_MS,
          f"casters, hold: the same spells as off ({spells['hold']}); {n} holds shown {shown} vsyncs "
          f"({enemy_hold} each), {ch['skipped']} skipped, in {sum(ch['phases_ms'][1:]):.0f} ms")
    # (actor:action:wound up:window:its tick) each enemy action's window where off's opens
    ticks = {m: sorted(e[1] + "@" + e[4] for e in acts[m] if e[0] != "0") for m in MODES}
    check(ticks["skip"] == ticks["off"] and ticks["hold"] == ticks["off"],
          f"casters: every enemy action's defence window opens at off's tick from its release: {ticks['off']} "
          f"(skip {ticks['skip']}, hold {ticks['hold']})")
    # The defence input around an enemy's release: Circle (a defence ability) pressed PRESS_DELAY vsyncs
    # after each, off and with the default enemy hold.
    pressed = {}
    for mode in ("press-off", "press-hold"):
        r = Run(mode, casters_snap, card, env, out, socket, fast=True)
        try:
            g = r.g
            g.call("skip_charging", mode=r.setting, who="all", pin=PIN, reset=True, name=NAME_SECONDS, **r.holds)
            r.information(True)
            r.map_defense()
            g.press("circle", vsyncs=3, settle=30)
            pressed[mode] = r.press_after_releases(PRESS_RUN)
            log = pathlib.Path(g.log).read_text(errors="replace")
            check("[UNIMPLEMENTED]" not in log and "[crash]" not in log, f"{mode}: no crash")
        finally:
            r.close()
    po, ph = pressed["press-off"], pressed["press-hold"]
    for mode, x in pressed.items():
        print(f"  {mode}: {x['releases']} enemy releases pressed after; attempts (actor:action:timer:window:success) "
              f"{x['presses']}; actions {x['ended']}; holds shown {x['phases_presented']} in {x['phases_ms']} ms")

    def judged(x):
        out = []
        for e in x["presses"].split():
            actor, action, timer, window, success = (int(v) for v in e.split(":"))
            # (vs_battle_updateBattleAbilityTiming: before the hit's window, FAST! or, earlier than its margin, TOO FAST!)
            label = ("early" if window == 0 or timer <= window else "on time" if success else "late")
            out.append((action, timer, window, success, label))
        return sorted(out)
    jo, jh = judged(po), judged(ph)
    check(jo and jh == jo,
          f"press: Circle {PRESS_DELAY} vsyncs after an enemy's release is judged as off judges it, with the "
          f"default enemy hold: {jh} (off {jo})")
    check(jo and all(j[4] == "early" for j in jo),
          f"press: off, a press right at an enemy's release is early (FAST! / TOO FAST!: before the hit's "
          f"window): {jo}")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
