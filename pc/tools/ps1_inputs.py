#!/usr/bin/env python3
"""Measure repository inputs to the Linux LP64 battle build.

The JSON includes counts of identical Python open events and the argv,
working directory and repository file arguments of each subprocess. The
table counts distinct read paths and the selected subprocess tools or file
arguments.
"""

import argparse
import atexit
import json
import os
import pathlib
import subprocess
import sys
import tempfile
from collections import Counter
from functools import lru_cache
from threading import Lock


ROOT = pathlib.Path(__file__).resolve().parents[2]
BASELINE = ROOT / "pc/tests/ps1_inputs_baseline.json"
BUILD = "pc/tools/build_boot.py"
# The census builds here, not into pc/build/boot64: the suites running beside it launch that binary (a rebuild in place replaced it under them).
SCRATCH_BUILD = "pc/build/ps1_inputs_boot64"
FILE_CATEGORIES = (
    "data/", "data/(root)", "disks/",
    "build/config", "build/data", "build/src", "build/assets", "build/other",
    "config/symbol_addrs", "config/splat.yaml", "config/Makefile", "config/other",
    "include/", "tools/", "src/",
)
BINUTILS = ("nm", "readelf", "objdump", "objcopy")
TOOL_CATEGORIES = (
    "subprocess/docker", "subprocess/mipsel-linux-gnu-*", "subprocess/gdb",
    *(f"subprocess/{tool} (build/)" for tool in BINUTILS),
)


def category(name):
    parts = name.split("/")
    if parts[0] == "data":
        return "data/" + (parts[1] if len(parts) > 2 else "(root)")
    if name == "Makefile":
        return "config/Makefile"
    if parts[0] == "config":
        if parts[-1] in ("symbol_addrs.txt", "symbol_addrs_private.txt"):
            return "config/symbol_addrs"
        if parts[-1] in ("splat.yaml", "Makefile"):
            return f"config/{parts[-1]}"
        return "config/other"
    if parts[0] == "build":
        subtree = "/".join(parts[:2])
        return subtree if subtree in FILE_CATEGORIES else "build/other"
    return parts[0] + "/" if len(parts) > 1 else parts[0]


def repo_path(path, base, root):
    # The checkout's data/ and disks/ can be symlinked to the private inputs.
    # Keep the path as seen by the build, normalizing . and .. lexically.
    full = os.path.normpath(os.path.join(base, os.fsdecode(path)))
    prefix = root + os.sep
    return full[len(prefix):].replace(os.sep, "/") if full.startswith(prefix) else None


def command_files(argv, cwd, root):
    """Existing input files named in argv, including ld's -T scripts via -L."""
    paths = set()
    search = [cwd]
    args = [part for arg in argv for part in (arg[4:].split(",") if arg.startswith("-Wl,") else [arg])]
    for index, arg in enumerate(args[:-1]):
        if arg == "-L":
            search.append(os.path.join(cwd, args[index + 1]))
        elif arg.startswith("-L") and len(arg) > 2:
            search.append(os.path.join(cwd, arg[2:]))
    operands = iter(args)
    for arg in operands:
        if arg in ("-o", "-MF", "-MT", "-MQ", "-L"):
            next(operands, None)
            continue
        if arg.startswith(("--script=", "--version-script=", "--dynamic-list=", "--just-symbols=")):
            arg = arg.split("=", 1)[1]
        elif arg.startswith("-T") and len(arg) > 2:
            arg = arg[2:]
        elif arg.startswith("@"):  # compiler response file
            arg = arg[1:]
        elif arg.startswith("-") or not arg:
            continue
        for directory in search:
            name = repo_path(arg, directory, root)
            if name and os.path.isfile(os.path.join(root, name)):
                paths.add(name)
                break
    return sorted(paths)


def install_build_audit(output, script):
    """Install the optional audit before the builder imports its other tools."""
    output = os.path.abspath(output)
    root = str(pathlib.Path(script).resolve().parents[2])
    opens, commands = Counter(), []
    open_lock = Lock()
    recording = True

    @lru_cache(maxsize=8192)
    def open_name(path, cwd):
        return repo_path(path, cwd, root)

    def audit(event, args):
        if not recording:
            return
        if event == "open":
            path, mode, flags = args
            if isinstance(path, (str, bytes)):
                path = os.fsdecode(path)
                name = open_name(path, root if os.path.isabs(path) else os.getcwd())
                if name:
                    with open_lock:
                        opens[name, mode, flags] += 1
        elif event == "subprocess.Popen":
            executable, argv, cwd, _ = args
            if isinstance(argv, (str, bytes)):
                argv = [argv]
            argv = [os.fsdecode(arg) for arg in argv]
            cwd = os.path.abspath(os.fsdecode(cwd)) if cwd is not None else os.getcwd()
            executable = os.fsdecode(executable)
            tool = os.path.basename(executable)
            docker = tool == "docker" or any(os.path.basename(arg) == "docker" for arg in argv)
            mips = sorted({name for arg in (executable, *argv)
                           if (name := os.path.basename(arg)).startswith("mipsel-linux-gnu-")})
            commands.append({"executable": executable, "argv": argv, "cwd": cwd,
                             "docker": docker, "mips_tools": mips,
                             "files": command_files(argv, cwd, root)})

    def write():
        nonlocal recording
        recording = False
        opened = [{"path": path, "category": category(path), "mode": mode, "flags": flags, "events": count}
                  for (path, mode, flags), count in opens.items()]
        pathlib.Path(output).write_text(json.dumps({"opens": opened, "subprocesses": commands}) + "\n")

    atexit.register(write)
    sys.addaudithook(audit)


def summarize(audit):
    names = {key: set() for key in (*FILE_CATEGORIES, *TOOL_CATEGORIES)}

    def add(path, key):
        if key in FILE_CATEGORIES or key.startswith("data/"):
            names.setdefault(key, set()).add(path)
        if key.startswith("data/"):
            names["data/"].add(path)

    for event in audit["opens"]:
        flags = event["flags"]
        if flags & os.O_ACCMODE != os.O_WRONLY and not flags & getattr(os, "O_DIRECTORY", 0):
            add(event["path"], event["category"])
    for command in audit["subprocesses"]:
        files = command["files"]
        for path in files:
            add(path, category(path))
        if command["docker"]:
            names["subprocess/docker"].add("docker")
        names["subprocess/mipsel-linux-gnu-*"].update(command["mips_tools"])
        tools = [os.path.basename(command["executable"]), *command["mips_tools"]]
        if "gdb" in tools:
            names["subprocess/gdb"].update(files)
        for binutil in BINUTILS:
            if any(tool == binutil or tool.endswith("-" + binutil) for tool in tools):
                names[f"subprocess/{binutil} (build/)"].update(p for p in files if p.startswith("build/"))
    return {key: sorted(value) for key, value in sorted(names.items())}


def measure(output):
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".ps1-inputs-", dir=output.parent) as temporary:
        raw = pathlib.Path(temporary) / "audit.json"
        # Install the hook in the build process before running the entry point.
        launcher = (
            "import runpy, sys\n"
            "sys.path.insert(0, 'pc/tools')\n"
            "from ps1_inputs import install_build_audit\n"
            "output, script, *args = sys.argv[1:]\n"
            "install_build_audit(output, script)\n"
            "sys.argv = [script, *args]\n"
            "runpy.run_path(script, run_name='__main__')\n"
        )
        result = subprocess.run([sys.executable, "-c", launcher, str(raw), BUILD,
                                 "--arch", "64", "--battle", "--verbose"], cwd=ROOT,
                                env={**os.environ, "ROOD_BUILD_OUT": SCRATCH_BUILD},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        if result.returncode:
            print(result.stdout, end="", file=sys.stderr)
            raise SystemExit(f"FAIL: {BUILD} exited {result.returncode}")
        if not raw.is_file():
            raise SystemExit(f"FAIL: {BUILD} produced no audit JSON")
        audit = json.loads(raw.read_text())
        if not audit["opens"] or not audit["subprocesses"]:
            raise SystemExit("FAIL: build audit is missing open or subprocess events")
        names = summarize(audit)
        counts = {key: len(value) for key, value in names.items()}
        raw.write_text(json.dumps({"counts": counts, "names": names, **audit}, indent=2) + "\n")
        raw.replace(output)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="fail if any count exceeds the baseline")
    mode.add_argument("--update", action="store_true", help="lower the baseline to the measured counts")
    parser.add_argument("--baseline", type=pathlib.Path, default=BASELINE)
    parser.add_argument("--output", type=pathlib.Path,
                        default=pathlib.Path(os.environ.get("ROOD_OUT", ROOT / "pc/build")) / "ps1_inputs.json")
    args = parser.parse_args()
    missing = [name for name in ("build", "data") if not (ROOT / name).is_dir()]
    if missing:
        print(f"SKIP: required input directories missing: {', '.join(missing)}")
        return 77
    if args.output.resolve() == args.baseline.resolve():
        parser.error("--output and --baseline must be different files")
    baseline = json.loads(args.baseline.read_text()) if args.check or args.update else {}

    counts = measure(args.output.resolve())
    print(f"{'Category':<38} {'Count':>6}")
    for key, count in counts.items():
        print(f"{key:<38} {count:6}")
    print(f"Audit: {args.output}")
    if args.check or args.update:
        rises = {key: value for key, value in counts.items() if value > baseline.get(key, 0)}
        if rises:
            for key, value in rises.items():
                print(f"FAIL: {key} rose from {baseline.get(key, 0)} to {value}")
            return 1
        if args.update:
            args.baseline.write_text(json.dumps(counts, indent=2) + "\n")
        elif any(counts.get(key, 0) < value for key, value in baseline.items()):
            print("Counts fell. Refresh the tool-query cache before using --update.")
        print("PASS: PS1 input counts did not rise")
    return 0


if __name__ == "__main__":
    sys.exit(main())
