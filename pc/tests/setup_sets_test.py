#!/usr/bin/env python3
"""The setup screen's data (pc/assets/ui/setup.json), without the game: the sets and the Custom pages hold what they may.

    python3 pc/tests/setup_sets_test.py

What a set's values are is the owner's to choose: this checks their shape and the rules, never a value."""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
MOTION = re.compile(r"interp|present_rate|present_pacing|smooth_motion")  # motion is always at the display's rate: never offered
GAMEPLAY = {"qol_fast_travel", "qol_skip_charging"}
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    data = json.loads((ROOT / "pc/assets/ui/setup.json").read_text())
    options = set(re.findall(r'"([a-z0-9_]+)"', (ROOT / "pc/plugins/rood.options/main.lua").read_text()))
    sets, pages = data["sets"], data["custom"]
    check(list(sets) == ["original", "enhanced"], "two sets: original and enhanced")
    check(set(sets["original"]) == set(sets["enhanced"]), "both sets decide the same keys")
    unknown = [k for k in sets["original"] if k not in options and k != "aa"]
    check(not unknown, f"every key of the sets is one Options writes ({unknown or len(sets['original'])})")
    check(all(isinstance(v, str) and v and "\n" not in v for s in sets.values() for v in s.values()), "every value is one word or line")
    detect = {k for s in sets.values() for k, v in s.items() if v == "detect"}
    check(detect <= {"lighting_preset", "aa"}, f"only what the game detects is \"detect\" ({sorted(detect)})")
    keys = [o["key"] for p in pages for o in p["options"]]
    check(len(keys) == len(set(keys)), "an option is on one page only")
    check(all(k in options or k == "aa" for k in keys), "every option is one Options has")
    sentences = [h for p in pages for o in p["options"] for h in (o["help"], *o.get("help_values", {}).values())]
    check(all(h.endswith(".") and len(re.findall(r"[.!?](?:\s|$)", h)) == 1 for h in sentences), "every option has one sentence, or one for each value")
    motion = [k for k in [*keys, *sets["original"]] if MOTION.search(k)]
    check(not motion, f"nothing about frame interpolation ({motion or 'none'})")
    check(GAMEPLAY <= set(keys), "what changes play is offered under Custom")
    on = {name: [k for k in GAMEPLAY if s.get(k, "0") != "0"] for name, s in sets.items()}
    check(not any("qol_skip_charging" in k for k in on.values()), f"no set skips battle charging ({on})")
    choices = [c["id"] for c in data["choices"]]
    check(choices == ["original", "enhanced", "custom"] and data["preselected"] in choices, f"three choices, {data['preselected']} preselected")
    unnamed = [(o["key"], s[o["key"]]) for p in pages for o in p["options"] for s in sets.values()
               if o["key"] in s and s[o["key"]] not in ("0", "1", "detect", *o.get("names", {}), *(c["value"] for c in o.get("choices", [])))]
    check(not unnamed, f"every word a set gives a Custom option has the name the page shows before it is written ({unnamed or 'all'})")
    print("FAIL: " + "; ".join(failures) if failures else "PASS: the setup's sets and pages hold what they may")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
