"""The Windows build's checks on weak names (pc/tools/coff_weak_refs.py).

With MinGW-w64: units with the fault are refused (data and functions, from code and from a table of pointers, in a
plain and a big object), and those without it pass (a strong definition, a weak one alone at the start of its section,
a weak one no reference names, a weak reference to another unit). The linked file shows why: the faulty unit and
another one address different places for the same name, the fixed one the same.

A weak function nothing defines is named and its references counted, and the linked file is refused where its address
would not be 0: at MinGW's own base above 4 GB, or low but movable. The code of each file shows the address it takes."""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from coff_weak_refs import absent, misplaced, reaches_zero  # noqa: E402

MINGW = "x86_64-w64-mingw32-"
if not shutil.which(MINGW + "gcc"):
    print("skip: no MinGW-w64")
    raise SystemExit(0)

failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


WEAK = "__attribute__((weak))"
HOST = '__attribute__((section(".data.host")))'
# `size` follows `base` in a section both share, as boot_runtime.c's do: one of them is away from its start (gcc
# chooses which), so each case looks at both.
SHARED = f"long long base {HOST} = 1; long long size {HOST} = 2;\n"
SET = "void set(void) { base = 3; size = 4; }\n"
DECLARED = f"extern long long base {WEAK}, size {WEAK};\n"
FUNCTIONS = "__attribute__((noinline)) int first(int x) { return x * 3; }\n__attribute__((noinline)) int second(int x) { return first(x) + 7; }\n"

with tempfile.TemporaryDirectory(prefix="rood-coff-weak-") as scratch:
    scratch = pathlib.Path(scratch)

    def build(name, text, *options):
        (scratch / f"{name}.c").write_text(text)
        out = scratch / f"{name}.obj"
        subprocess.run([MINGW + "gcc", "-O2", "-mcmodel=small", *options, "-c", str(scratch / f"{name}.c"), "-o", str(out)], check=True)
        return out

    def names(obj):
        return {name for name, *_ in misplaced(obj)}

    sections = ("-ffunction-sections", "-fdata-sections")
    faulty = build("faulty", DECLARED + SHARED + SET, *sections)
    check(len(names(faulty)) == 1, f"weak definitions sharing a section, set by their unit: refused {misplaced(faulty)}")
    check(names(build("big", DECLARED + SHARED + SET, *sections, "-Wa,-mbig-obj")) == names(faulty), "the same in a big object")
    check(len(names(build("table", DECLARED + SHARED + "void* table[] = { &base, &size };\n", *sections))) == 1,
          "the same from a table of pointers")
    function = f"extern int second(int) {WEAK};\n" + FUNCTIONS + "int (*table[])(int) = { second };\n"
    check(names(build("function", function)) == {"second"}, "a weak function away from its section's start, in a table: refused")
    check(not names(build("function_sections", function, *sections)), "the same function in a section of its own: passes")
    check(not names(build("alone", DECLARED + "long long base = 1, size = 2;\n" + SET, *sections)),
          "weak definitions each in a section of its own: pass")
    check(not names(build("unused", DECLARED + SHARED, *sections)), "weak definitions their unit never refers to: pass")
    fixed = build("fixed", SHARED + SET, *sections)
    check(not names(fixed), "strong definitions sharing a section: pass")
    other = build("other", DECLARED + "void set(void);\nlong long get(void) { return (&size ? size : 0) + (&base ? base : 0); }\n"
                  "int main(void) { set(); return get() != 7; }\n", *sections)
    check(not names(other), "weak references to another unit's definitions: pass")

    def places(owner):
        """The addresses set() writes and get() reads in the linked program."""
        exe = scratch / f"{owner.stem}.exe"
        subprocess.run([MINGW + "gcc", str(other), str(owner), "-o", str(exe)], check=True)
        return [set(re.findall(r"\(%rip\).*# ([0-9a-f]+)", subprocess.run(
            [MINGW + "objdump", "-d", f"--disassemble={name}", str(exe)], check=True, capture_output=True, text=True).stdout))
            for name in ("set", "get")]

    written, read = places(fixed)
    check(len(written) == 2 and written <= read, f"fixed: the other unit reads what the owner writes ({sorted(written)}, {sorted(read)})")
    written, read = places(faulty)
    # (an assembler that writes neutral references would make this unit right as well: the check is stricter then, not wrong)
    print(f"note faulty: the owner writes {sorted(written)}, the other unit reads {sorted(read)}"
          + ("" if written <= read else ": two places for one name"))

    caller = build("caller", f"extern void missing(void) {WEAK};\nextern int present(void) {WEAK};\n"
                   "int main(void) { if (missing) missing(); return present ? present() : 1; }\n", *sections)
    owner = build("owner", "int present(void) { return 0; }\n", *sections)
    for name, options, right in (
            ("high", [], False),
            ("movable", ["-Wl,--image-base=0x400000", "-Wl,--dynamicbase", "-Wl,--disable-high-entropy-va"], False),
            ("low", ["-Wl,--image-base=0x400000", "-Wl,--disable-dynamicbase", "-Wl,--disable-high-entropy-va"], True)):
        exe = scratch / f"{name}.exe"
        subprocess.run([MINGW + "gcc", str(caller), str(owner), *options, "-o", str(exe)], check=True)
        listed = subprocess.run([MINGW + "nm", "--defined-only", str(exe)], check=True, capture_output=True, text=True).stdout
        missing = absent([caller, owner], {line.split()[2] for line in listed.splitlines() if len(line.split()) == 3})
        check(set(missing) == {"missing"} and missing["missing"] >= 2, f"{name}: the absent weak name is found, the present one not ({missing})")
        why = reaches_zero(exe)
        check(not why if right else bool(why), f"{name}: {'passes' if right else 'refused: ' + why}")
        code = subprocess.run([MINGW + "objdump", "-d", "--disassemble=main", str(exe)], check=True, capture_output=True, text=True).stdout
        taken = {int(a, 16) for a in re.findall(r"lea.*\(%rip\).*# ([0-9a-f]+)", code)}
        check((0 in taken) == (name != "high"), f"{name}: the addresses its code takes, as linked: {sorted(map(hex, taken))}")

print(f"{len(failures)} failures" if failures else "coff_weak_refs: all passed")
raise SystemExit(1 if failures else 0)
