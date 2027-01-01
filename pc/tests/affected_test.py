#!/usr/bin/env python3
"""The --changed selector (affected.py, affected.toml) and the quick lane:
tracked files only, tool folders ignored, no full-suite fallback, long suites
only when touched, and recent merges selecting tens of suites, not all."""
import contextlib
import io
import pathlib
import statistics
import subprocess
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

import affected
import run


def all_suites(renderer="vulkan"):
    args = run.default_args()
    args.renderer = renderer
    args.save = pathlib.Path(__file__)  # an existing file: the suites that need a card are listed too
    return run.renderer_suites(args, "egl")


class ChangedFilesTest(unittest.TestCase):
    """changed_files on a scratch repository."""

    def git(self, *args):
        return subprocess.run(["git", "-C", str(self.root), *args], capture_output=True, text=True,
                              check=True).stdout

    def commit(self, files, message):
        for name, text in files.items():
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            self.git("add", name)
        self.git("commit", "-q", "-m", message)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.tmp.name)
        self.git("init", "-q", "-b", "main")
        self.git("config", "user.email", "test@example.com")
        self.git("config", "user.name", "test")
        self.commit({"README.md": "a\n", "pc/src/a.c": "1\n", "pc/src/b.c": "1\n"}, "base")
        self.patch = patch.object(affected, "ROOT", self.root)
        self.patch.start()

    def tearDown(self):
        self.patch.stop()
        self.tmp.cleanup()

    def test_untracked_and_tool_folders_never_count(self):
        self.git("branch", "base")
        self.commit({"pc/src/a.c": "2\n"}, "change a")
        (self.root / ".kameosa/worktrees/x").mkdir(parents=True)
        (self.root / ".kameosa/worktrees/x/file.c").write_text("x")
        (self.root / ".claude").mkdir()
        (self.root / ".claude/settings.json").write_text("{}")
        (self.root / "pc/src/new_untracked.c").write_text("x")
        (self.root / "pc/src/b.c").write_text("2\n")  # a tracked edit, uncommitted
        self.assertEqual(affected.changed_files("base"), ["pc/src/a.c", "pc/src/b.c"])

    def test_tool_folders_dropped_even_when_tracked(self):
        self.git("branch", "base")
        self.commit({".kameosa/state.json": "{}", ".claude/x.md": "x", "pc/src/a.c": "3\n"}, "tracked tools")
        self.assertEqual(affected.changed_files("base"), ["pc/src/a.c"])

    def test_branch_behind_base_counts_only_its_own_commits(self):
        self.git("checkout", "-q", "-b", "work")
        self.commit({"pc/src/a.c": "work\n"}, "work")
        self.git("checkout", "-q", "main")
        self.commit({"pc/src/b.c": "main moved\n"}, "main moves on")
        self.git("checkout", "-q", "work")
        self.assertEqual(affected.changed_files("main"), ["pc/src/a.c"])

    def test_published_snapshot_uses_the_tree_diff(self):
        # A snapshot: main's tree as one commit with no shared recent history.
        for i in range(3):
            self.commit({f"src/f{i}.c": "x\n"}, f"history {i}")
        tree = self.git("rev-parse", "HEAD^{tree}").strip()
        snapshot = self.git("commit-tree", tree, "-m", "snapshot").strip()
        self.git("branch", "public", snapshot)
        self.commit({"pc/src/a.c": "after publish\n"}, "unpublished")
        self.assertEqual(affected.changed_files("public"), ["pc/src/a.c"])
        self.assertEqual(affected.base_revision("public"), snapshot)

    def test_base_revision_of_a_branch_is_the_merge_base(self):
        fork = self.git("rev-parse", "HEAD").strip()
        self.git("checkout", "-q", "-b", "work")
        self.commit({"pc/src/a.c": "work\n"}, "work")
        self.git("checkout", "-q", "main")
        self.commit({"pc/src/b.c": "main moved\n"}, "main moves on")
        self.git("checkout", "-q", "work")
        self.assertEqual(affected.base_revision("main"), fork)


class SelectTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.suites = all_suites()
        cls.names = {s.name for s in cls.suites}
        cls.table = affected.load_table()
        cls.broad = set(affected.expander(list(cls.names), cls.table)(["@broad"]))

    def select(self, *files):
        return affected.select(list(files), self.suites, self.table)

    def test_every_name_in_the_table_exists(self):
        names = {s.name for r in ("vulkan", "null") for s in all_suites(r)}
        table = self.table
        entries = [("core", table["core"]["suites"]), ("baseline", table["baseline"]["suites"]),
                   ("default", table["default"]["suites"]), ("shared", table["shared"]["suites"])]
        entries += [(f"set {k}", v) for k, v in table["sets"].items()]
        entries += [(f"quick {k}", v) for k, v in table["quick"].items()]
        entries += [(f"long {e['paths'][:1]}", e["suites"]) for e in table["long"]]
        entries += [(f"rule {r['paths'][:2]}", r["suites"]) for r in table["rule"]]
        expand = affected.expander(sorted(names), table)
        for where, patterns in entries:
            for pattern in patterns:
                with self.subTest(where=where, pattern=pattern):
                    self.assertTrue(expand([pattern]), f"{pattern} names no suite")

    def test_no_file_selects_every_suite(self):
        for path in ["pc/src/brand_new_file.c", "pc/tools/rood_rpc.py", "pc/src/game/SLUS_010.40/main.c",
                     "pc/src/vk_hw.c", "pc/tests/run.py", "include/common.h", "weird/place.txt"]:
            with self.subTest(path=path):
                sel = self.select(path)
                self.assertLess(len(sel.reasons), 40, sorted(sel.reasons))

    def test_unknown_file_selects_the_default_set_with_a_warning(self):
        sel = self.select("weird/place.txt")
        self.assertEqual(sel.unknown, ["weird/place.txt"])
        self.assertEqual(set(sel.reasons), set(affected.expander(list(self.names), self.table)(["@default"])))
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            affected.report(sel, len(self.suites))
        self.assertIn("warning: no rule", out.getvalue())
        self.assertNotIn("the full suite", out.getvalue())

    def test_core_files_select_the_broad_set(self):
        for path in ["pc/tools/rood_rpc.py", "pc/src/boot_runtime.c"]:
            with self.subTest(path=path):
                sel = self.select(path)
                self.assertTrue(self.broad <= set(sel.reasons))
                self.assertLess(len(sel.reasons), len(self.broad) + 10)

    # main.c's suites beyond the broad set, each for what in main.c it covers: a rule that adds a suite main.c cannot
    # affect, or loses one of these, fails by name.
    MAIN_C_EXTRAS = {
        "kept_runs_smoke": "_drawResetFade, the soft reset's draw at once",
        "gimmick_fall_heap_smoke": "the heap's free check (ROOD_HEAP_CHECK)",
        "heap_growth_smoke": "_growHeap and vs_main_initHeap",
        "ui_ashley_smoke": "the model viewers' heap check reads vs_main_heapCapacity and main.c's growth",
        "ui_bestiary_viewer_smoke": "the model viewers' heap check reads vs_main_heapCapacity and main.c's growth",
        "name_table_check": "every source file: a scoped name outside its owner, a placeholder member named since",
        "load_screen_smoke": "the load picture and the vblank waits not slept (pc_room_load_begin)",
        "room_load_smoke": "the load picture and the vblank waits not slept (pc_room_load_begin)",
        "quit_smoke": "the quit to title hook in processPadState",
        "file_cue_smoke": "pc_file_cue_hold",
        "sound_view_smoke": "pc_sound_seen, where a sound in the world is heard from",
        "audio_golden_smoke": "pc_sound_seen, where a sound in the world is heard from",
        "save_picture_smoke": "MENU7's save path waits in pc_file_cue_hold",
    }

    def test_main_c_selects_the_broad_set_and_its_named_extras(self):
        sel = set(self.select("pc/src/game/SLUS_010.40/main.c").reasons)
        self.assertTrue(self.broad <= sel, sorted(self.broad - sel))
        self.assertEqual(sorted(sel - self.broad), sorted(self.MAIN_C_EXTRAS))

    def test_docs_and_selector_changes(self):
        self.assertFalse(self.select("pc/docs/Testing.md", "README.md").reasons)
        self.assertEqual(set(self.select("pc/tests/affected.toml").reasons), {"affected_test", "verify_args_test"})

    def test_shared_test_module_selects_the_broad_set(self):
        sel = self.select("pc/tests/checkpoints.py")
        self.assertLess(len(sel.reasons), len(self.broad) + 10)
        sel = self.select("pc/tests/golden_frames.py")  # imported by many; it is also a suite's script
        self.assertIn("golden_frames", sel.reasons)
        self.assertLess(len(sel.reasons), len(self.broad) + 10)


class QuickLaneTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.table = affected.load_table()
        cls.lanes = {r: all_suites(r) for r in ("vulkan", "null")}

    def lane(self, renderer, *files):
        suites = self.lanes[renderer]
        sel = affected.select(list(files), suites, self.table)
        return affected.quick_lane(sel, suites, renderer, self.table, run.NULL_SAFE)

    def test_docs_only_runs_nothing(self):
        for renderer in self.lanes:
            self.assertEqual(self.lane(renderer, "pc/docs/Testing.md").names, [])

    def test_fixed_extras(self):
        vk = self.lane("vulkan", "pc/src/ui/ui_map.cpp")
        self.assertIn("ctest", vk.names)
        null = self.lane("null", "pc/src/ui/ui_map.cpp")
        self.assertEqual(null.names, ["null_backend_smoke"])

    def test_long_suites_only_when_touched(self):
        vk = self.lane("vulkan", "pc/src/game/BATTLE/BATTLE.PRG/146C.c")
        for name in ("soak", "skip_charging_smoke", "charge_skip_soak"):
            self.assertNotIn(name, vk.names)
            self.assertIn(name, vk.skipped_long)
        self.assertIn("damage_numbers_smoke", vk.names)
        self.assertIn("skip_charging_smoke", self.lane("vulkan", "pc/src/charge_skip.c").names)
        self.assertIn("soak", self.lane("vulkan", "pc/tests/soak.py").names)

    def test_recent_merges_select_tens_not_all(self):
        """The last merges on main (none in a published snapshot's history):
        each quick Vulkan lane well under the full suite, most of them tens.
        A merge that changes the test runner or the selector itself selects
        most suites by design, so it is left out."""
        log = subprocess.run(["git", "-C", str(run.ROOT), "log", "--merges", "--first-parent", "-25",
                              "--format=%H", "HEAD"], capture_output=True, text=True)
        merges = log.stdout.split()
        if log.returncode or len(merges) < 5:
            self.skipTest("no merge history here")
        runner = {"pc/tests/run.py", "pc/tests/affected.py", "pc/tests/affected.toml", "pc/tests/affected_test.py"}
        total = len(self.lanes["vulkan"])
        counts = []
        for merge in merges:
            files = subprocess.run(["git", "-C", str(run.ROOT), "diff", "--name-only", "--no-renames",
                                    f"{merge}^1", merge], capture_output=True, text=True, check=True).stdout.split()
            if runner & set(files):
                continue
            counts.append(len(self.lane("vulkan", *files).names))
        self.assertLess(max(counts), total * 0.7, counts)
        self.assertLess(statistics.median(counts), 80, counts)


class Names(unittest.TestCase):
    def test_an_unknown_name_stops_the_run(self):
        """One among real names too: nothing is run without it, and the closest real name is told."""
        asked = [sys.executable, str(run.ROOT / "pc/tests/run.py"), "affected_test", "snapshot_equivalence_smoke"]
        done = subprocess.run(asked + ["--list"], capture_output=True, text=True)
        self.assertEqual((done.returncode, done.stdout), (2, ""), done.stderr)
        self.assertIn("the closest: snapshot_equivalence,", done.stderr)


if __name__ == "__main__":
    unittest.main()
