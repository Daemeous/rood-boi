#!/usr/bin/env python3
"""An existing card save's container imports unchanged (pc/src/ui/container_store.c).

The project's own card fixtures (card_fixtures.py, never pc/user): the first save of the test card
(pc/build/test-card1.mcd, or --card) with its own container, and the same save carrying a container built
from its own bag (card_fixtures.build_container: a weapon with blade, grip and gems, a shield with a gem,
an armor, loose gems, two misc stacks). Each container section is decoded from the card, imported into the
resident store and written back as a card image gets it (container_ops_probe --import): the bytes must be
the same. Skipped (77) without a card.

    python3 pc/tests/container_import_check.py [--card pc/build/test-saves]"""
import argparse
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import card_fixtures as cf  # noqa: E402

BAG_AT, BAG_SIZE = 0x7C8, 0xF00  # savedata_t.inventory (MENU7 260.c)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    card = cf.card_source(args.card)  # (a card image: the import is the subject)
    if not card.exists():
        print("container_import_check: no card, skipped")
        return 77
    with tempfile.TemporaryDirectory(prefix="container-import-") as tmp:
        tmp = pathlib.Path(tmp)
        probe = tmp / "container_ops_probe"
        cf.build_probe(probe)
        layout = cf.container_layout(probe=probe)
        payload = cf.first_save(card)
        plain = cf.decode(payload)
        built, made = cf.build_container(bytes(plain[BAG_AT:BAG_AT + BAG_SIZE]), layout)
        sections = {"the card's own": bytes(plain[cf.CONTAINER_AT:cf.CONTAINER_AT + layout["container"]]),
                    "built from its bag": bytes(cf.decode(cf.with_container(payload, built))
                                                [cf.CONTAINER_AT:cf.CONTAINER_AT + layout["container"]])}
        failed = 0
        for name, section in sections.items():
            path = tmp / "section.bin"
            path.write_bytes(section)
            run = subprocess.run([str(probe), "--import", str(path)], capture_output=True, text=True)
            print(f"{name}: {run.stdout.strip()} (exit {run.returncode})")
            failed += run.returncode != 0
        if not any(sections["built from its bag"]):
            print("the built container is empty: the fixture did not build")
            failed += 1
        print("container_import_check:", "FAILED" if failed else "ok")
        return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
