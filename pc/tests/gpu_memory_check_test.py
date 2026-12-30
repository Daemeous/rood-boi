#!/usr/bin/env python3
"""A test game whose own log holds a failed Vulkan allocation (the graphics card out of memory) fails its suite: rood_rpc's
check (Game.close, and the script's exit), run.py's look at every log under a suite's output directory.

    python3 pc/tests/gpu_memory_check_test.py"""
import pathlib
import subprocess
import sys
import tempfile
import unittest

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import run  # noqa: E402  (run.py puts pc/tools on the path)
import rood_rpc  # noqa: E402

FAILED = "[vk] vkAllocateMemory failed (-2)\n"
END = "[snapshot] (end of the saved log)\n"


class Check(unittest.TestCase):
    def test_a_log_without_the_line_passes(self):
        self.assertEqual(rood_rpc.gpu_memory_failures("[vk] device: llvmpipe\n[rpc] listening\n"), 0)

    def test_a_log_with_the_line_fails(self):
        self.assertEqual(rood_rpc.gpu_memory_failures("[vk] device\n" + FAILED * 3 + "[rpc] listening\n"), 3)

    def test_the_saved_log_of_a_resumed_game_is_not_its_own(self):
        self.assertEqual(rood_rpc.gpu_memory_failures(FAILED * 5 + END + "[snapshot] resumed\n"), 0)
        self.assertEqual(rood_rpc.gpu_memory_failures(FAILED * 5 + END + FAILED + END + FAILED * 2), 2)

    def test_the_message(self):
        with tempfile.TemporaryDirectory() as d:
            log = pathlib.Path(d) / "game.log"
            log.write_text(FAILED * 2)
            self.assertEqual(rood_rpc.gpu_memory_check(log),
                             f"FAIL: the graphics card ran out of memory: 2 failed Vulkan allocations (vkAllocateMemory) in {log}")
            log.write_text("[vk] device\n")
            self.assertIsNone(rood_rpc.gpu_memory_check(log))
            self.assertIsNone(rood_rpc.gpu_memory_check(pathlib.Path(d) / "gone.log"))

    def test_run_looks_at_every_log_of_a_suite(self):
        with tempfile.TemporaryDirectory() as d:
            out = pathlib.Path(d)
            (out / "game.log").write_text("[vk] device\n")
            (out / "deeper").mkdir()
            (out / "deeper/resume.log").write_text(FAILED + END + "[snapshot] resumed\n")
            self.assertEqual(run.gpu_memory_lines(out), [])
            (out / "deeper/started-by-hand.log").write_text(FAILED)
            found = run.gpu_memory_lines(out)
            self.assertEqual(len(found), 1)
            self.assertIn("ran out of memory: 1 failed", found[0])
            self.assertIn("started-by-hand.log", found[0])

    def test_a_script_that_said_pass_exits_1_with_the_message_last(self):
        script = ("import sys; sys.path.insert(0, %r); import rood_rpc\n"
                  "rood_rpc._gpu_memory_failures.append(rood_rpc.gpu_memory_message(4, 'game.log'))\n"
                  "print('PASS: everything')\n") % str(HERE.parent / "tools")
        p = subprocess.run([sys.executable, "-c", script], capture_output=True, text=True, timeout=60)
        self.assertEqual(p.returncode, 1)
        self.assertEqual(p.stdout.strip().splitlines()[-1],
                         "FAIL: the graphics card ran out of memory: 4 failed Vulkan allocations (vkAllocateMemory) in game.log")


if __name__ == "__main__":
    unittest.main()
