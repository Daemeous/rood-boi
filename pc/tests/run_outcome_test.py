#!/usr/bin/env python3
"""run.py's exit status and last line (run.py outcome): a skip is never a pass; and its
list of suites that start from a checkpoint names suites.

    python3 pc/tests/run_outcome_test.py"""
import argparse
import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run  # noqa: E402


def results(**got):
    return {name: (result,) for name, result in got.items()}


class Outcome(unittest.TestCase):
    def test_all_pass(self):
        self.assertEqual(run.outcome(["a", "b"], results(a="PASS", b="PASS"), []), (0, "2/2 passed"))

    def test_unnamed_skip_is_listed_and_passes(self):
        status, line = run.outcome(["a", "b"], results(a="PASS", b="SKIP"), [])
        self.assertEqual(status, 0)
        self.assertEqual(line, "1/2 passed, 1 skipped (b)")

    def test_named_skip_fails(self):
        status, line = run.outcome(["a_check", "b_check"], results(a_check="PASS", b_check="SKIP"), ["b_check"])
        self.assertEqual(status, 1)
        self.assertIn("1 skipped (b_check)", line)
        self.assertIn("a suite named on the command line skipped (b_check)", line)

    def test_skip_of_a_suite_no_pattern_names_passes(self):
        status, line = run.outcome(["a_check", "b_smoke"], results(a_check="PASS", b_smoke="SKIP"), ["check"])
        self.assertEqual((status, line), (0, "1/2 passed, 1 skipped (b_smoke)"))

    def test_failure_fails_with_or_without_skips(self):
        self.assertEqual(run.outcome(["a", "b"], results(a="FAIL (1)", b="SKIP"), [])[0], 1)
        self.assertEqual(run.outcome(["a"], results(a="TIMEOUT"), [])[0], 1)

    def test_not_run_fails(self):
        self.assertEqual(run.outcome(["a"], {}, []), (1, "0/1 passed"))


class Names(unittest.TestCase):
    def test_every_checkpoint_suite_is_a_suite(self):
        """A name in CHECKPOINT_SUITES that is no suite (a typing slip, two names joined for want of a comma) leaves its suite out."""
        names = {s.name for r in ("vulkan", "null") for s in run.renderer_suites(argparse.Namespace(**{**vars(run.default_args()), "renderer": r}), "egl")}
        self.assertEqual(sorted(run.CHECKPOINT_SUITES - names), [])


if __name__ == "__main__":
    unittest.main()
