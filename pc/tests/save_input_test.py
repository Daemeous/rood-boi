#!/usr/bin/env python3
"""CPU-only checks of the tests' save inputs (rood_rpc.save_copy, save_digest, the save root's seeding; the checkpoint
key, checkpoints._file_hash): a native save folder and a card image alike. The JSON save fixtures (save_fixtures.py)
on the pinned saves when they are there."""
import os
import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_TEST_SNAPSHOT_DIR", tempfile.gettempdir())
import rood_rpc  # noqa: E402
import checkpoints  # noqa: E402
import save_fixtures as sf  # noqa: E402
import test_saves  # noqa: E402


class SaveInputTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.dir.name)
        self.saves = self.root / "saves"
        (self.saves / "slot1").mkdir(parents=True)
        (self.saves / "slot1/BASLUS-01040VAG1.json").write_text('{"version":1}')
        (self.saves / "slot1/imported.txt").write_text("some/card.mcd\n")
        self.card = self.root / "card.mcd"
        self.card.write_bytes(b"MC" + bytes(100))

    def tearDown(self):
        self.dir.cleanup()

    def test_folder_copy_leaves_the_import_record(self):
        copy = rood_rpc.save_copy(self.saves, self.root / "copy")
        self.assertTrue((copy / "slot1/BASLUS-01040VAG1.json").is_file())
        self.assertFalse((copy / "slot1/imported.txt").exists())
        (copy / "slot1/BASLUS-01040VAG2.json").write_text("{}")
        rood_rpc.save_copy(self.saves, copy)  # a second copy replaces the first
        self.assertFalse((copy / "slot1/BASLUS-01040VAG2.json").exists())

    def test_card_copy(self):
        copy = rood_rpc.save_copy(self.card, self.root / "copy.mcd")
        self.assertEqual(copy.read_bytes(), self.card.read_bytes())

    def test_digest_and_key_follow_the_saves(self):
        copy = rood_rpc.save_copy(self.saves, self.root / "copy")
        self.assertEqual(checkpoints._file_hash(copy), checkpoints._file_hash(self.saves))  # imported.txt is not part of it
        before = rood_rpc.save_digest(copy)
        (copy / "slot1/BASLUS-01040VAG1.json").write_text('{"version":2}')
        self.assertNotEqual(rood_rpc.save_digest(copy), before)
        self.assertNotEqual(checkpoints._file_hash(copy), checkpoints._file_hash(self.saves))
        self.assertIn("-saves", checkpoints._paths("save_room", self.saves)[1].name)
        self.assertIn("-card", checkpoints._paths("save_room", self.card)[1].name)

    def test_seed_once(self):
        root = self.root / "game-saves"
        rood_rpc._seed_saves(self.saves, root)
        self.assertTrue((root / "slot1/BASLUS-01040VAG1.json").is_file())
        self.assertFalse((root / "slot1/imported.txt").exists())
        (root / "slot1/BASLUS-01040VAG1.json").unlink()  # deleted in the game: stays deleted on the next launch
        rood_rpc._seed_saves(self.saves, root)
        self.assertFalse((root / "slot1/BASLUS-01040VAG1.json").exists())


def pinned_saves():
    """The pinned saves if they are made (never made here: that needs the game)."""
    env = os.environ.get("ROOD_TEST_SAVES")
    found = [pathlib.Path(env)] if env else [root / "pc/build/test-saves" for root in test_saves._checkouts()]
    return next((f for f in found if sf.save_path(f).is_file()), None)


class SaveFixturesTest(unittest.TestCase):
    def setUp(self):
        self.source = pinned_saves()
        if not self.source:
            self.skipTest("no pinned saves (pc/build/test-saves)")
        self.dir = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.dir.name)

    def tearDown(self):
        self.dir.cleanup()

    def test_container(self):
        made = sf.container_saves(self.source, self.root / "box")
        save = sf.read(self.root / "box")
        state, store = save["state"], save["storage"]
        self.assertEqual(state["settings"]["containerEmpty"], 0)
        self.assertEqual(store["available"], 1)
        self.assertEqual(made["gems"], len(store["gems"]))
        weapon = store["weapons"][0]
        self.assertEqual((weapon["blade"], weapon["grip"]), (1, 1))
        self.assertEqual(store["blades"][0]["weapon"], 1)
        self.assertEqual(store["grips"][0]["weapon"], 1)
        for category in sf.CATEGORIES:  # the narrow container and the store hold the same items, in the same order
            narrow = [e for e in state["container"][category] if e["index"]]
            self.assertEqual(len(narrow), len(store[category]), category)
            self.assertEqual([e["index"] for e in narrow], list(range(1, len(narrow) + 1)), category)
            for entry in store[category]:
                self.assertEqual(entry["item"]["index"], 0, category)
        for gem in store["gems"]:
            parent = state["container"]["shields" if gem["inShield"] else "weapons"]
            self.assertTrue(gem["parent"] == 0 or parent[gem["parent"] - 1]["index"], gem)
        self.assertFalse(any(e["item"]["isEquipped"] for e in store["weapons"]))
        self.assertFalse(any(e["item"]["isEquipped"] for e in store["shields"]))

    def test_container_none_is_a_generation_ahead(self):
        sf.container_saves(self.source, self.root / "box")
        sf.container_saves(self.source, self.root / "none", kind="container_none")
        box, none = sf.read(self.root / "box"), sf.read(self.root / "none")
        self.assertEqual(none["state"]["fileIdentity"]["generation"], box["state"]["fileIdentity"]["generation"] + 1)
        none["state"]["fileIdentity"]["generation"] -= 1
        self.assertEqual(box, none)

    def test_one_and_the_source_untouched(self):
        before = rood_rpc.save_digest(self.source)
        sf.one(self.source, self.root / "one")
        sf.container_saves(self.source, self.root / "box")
        self.assertEqual(sf.read(self.root / "one"), sf.read(self.source))
        self.assertEqual(sorted(p.name for p in (self.root / "one").rglob("*.json")), ["BASLUS-01040VAG1.json"])
        self.assertEqual(rood_rpc.save_digest(self.source), before)
        with self.assertRaises(ValueError):
            sf.read(self.root / "absent")


if __name__ == "__main__":
    unittest.main()
