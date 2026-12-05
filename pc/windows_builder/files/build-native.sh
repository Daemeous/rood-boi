#!/bin/bash
# rood-boi builder, native Windows side: runs in the builder's own MSYS2 (MINGW64), without WSL.
# Started by build.ps1 -Native, which has set up MSYS2, a portable Python and the PS1 build tools.
#   build-native.sh <output dir> <disc .bin> <repository> <branch> <merlose 0/1>
#                   <max stat items 0/1> <choosable bonus wheel 0/1> <bigger inventory 0/1>
# Environment: ROOD_NATIVE = the folder with msys64, python and tools (Windows path).
set -euo pipefail

OUT=$(cygpath -u "$1") DISC=$(cygpath -u "$2") REPO=$3 BRANCH=$4 MERLOSE=$5 MAXSTATS=$6 WHEEL=$7
BIGINV=${8:-0}
NATIVE=$(cygpath -u "$ROOD_NATIVE")
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$NATIVE/rood-boi
PYTHON=$NATIVE/python/tools/python.exe
TOOLS=$NATIVE/tools
PLAY="$OUT/rood-boi"
export PATH="$TOOLS/bin:$PATH"
exec 3>&1  # the console, for the progress bar
exec > >(tee -a "$OUT/build.log") 2>&1
echo "=== $(date) (native) ==="

step() { echo; echo "== $* =="; }

# The console shows a progress bar for each program built; build_boot.py's own messages go to
# build.log only (and the end of them to the console when it fails).
progress_build() {  # <what is built> <command...>
    local what=$1 part rc
    shift
    part=$(mktemp)
    printf '  [%s]   0%%  %s: starting' "...................." "$what" >&3
    set +e
    { ROOD_BUILD_PROGRESS=1 "$@" 2>&1; echo "@@exit $?"; } | {
        last=-1
        while IFS= read -r line; do
            case $line in
            "@@progress "*)
                read -r _ n total <<< "$line"
                pct=$(( n * 100 / total ))
                [ "$pct" -gt 99 ] && pct=99
                if [ "$pct" != "$last" ]; then
                    last=$pct
                    fill=$(( pct / 5 ))
                    bar=$(printf '%*s' "$fill" '' | tr ' ' '#')$(printf '%*s' $(( 20 - fill )) '' | tr ' ' '.')
                    if [ "$n" -ge "$total" ]; then state="linking"; else state="$n/$total files"; fi
                    printf '\r  [%s] %3d%%  %s: %s     ' "$bar" "$pct" "$what" "$state" >&3
                fi ;;
            "@@exit "*) echo "${line#@@exit }" > "$part.rc" ;;
            *) printf '%s\n' "$line" >> "$part" ;;
            esac
        done
    }
    rc=$(cat "$part.rc" 2>/dev/null || echo 1)
    cat "$part" >> "$OUT/build.log"
    if [ "$rc" = 0 ]; then
        printf '\r  [####################] 100%%  %s: done                    \n' "$what" >&3
        grep -h "compile, .* fail" "$part" | tail -1 >&3 || true
    else
        printf '\n' >&3
        tail -30 "$part" >&3
    fi
    rm -f "$part" "$part.rc"
    set -e
    return "$rc"
}

step "2/5 Source code ($REPO, $BRANCH)"
if [ -d "$SRC/.git" ]; then
    cd "$SRC"
    git remote set-url origin "$REPO"
    git fetch -q origin "$BRANCH"
    git checkout -q -B "$BRANCH" FETCH_HEAD
    git reset -q --hard FETCH_HEAD
    git submodule update -q --init --recursive
else
    git clone -q --recursive -b "$BRANCH" "$REPO" "$SRC"
    cd "$SRC"
fi
git log -1 --format='%h %s'

# The decompilation's Makefiles download Linux programs (the PS1 compilers, mkpsxiso, xdelta):
# put Windows ones where they look instead.
for v in 2.7.2-psx 2.7.2-cdk 2.8.1-psx; do
    mkdir -p tools/old-gcc/$v
    cmp -s "$TOOLS/old-gcc/$v/cc1.exe" tools/old-gcc/$v/cc1.exe || cp "$TOOLS/old-gcc/$v/cc1.exe" tools/old-gcc/$v/
done
if [ ! -f tools/mkpsxiso/dumpsxiso.exe ]; then
    mkdir -p tools/mkpsxiso
    curl -fsSL -o /tmp/mkpsxiso.zip https://github.com/Lameguy64/mkpsxiso/releases/download/v2.30/mkpsxiso-2.30-win64.zip
    unzip -q -j -o /tmp/mkpsxiso.zip -d tools/mkpsxiso
fi
if [ ! -f tools/xdelta/xdelta3.exe ]; then
    mkdir -p tools/xdelta
    curl -fsSL -o /tmp/xdelta.zip https://github.com/jmacd/xdelta/releases/download/v3.2.2/xdelta3-3.2.2-windows-x86_64.zip
    unzip -q -j -o /tmp/xdelta.zip -d tools/xdelta
fi
cp "$HERE/native-helpers/xdelta3-inplace" tools/xdelta/
# The decompilation's Python tools, in their own environment (Windows CPython: PyPI has its
# packages ready-built); sitecustomize.py keeps their piped output in Unix line endings.
if [ ! -x tools/python/Scripts/python.exe ] || [ requirements.txt -nt tools/python ]; then
    echo "setting up the Python tools"
    "$PYTHON" -m venv tools/python
    tools/python/Scripts/python.exe -m pip install --quiet --disable-pip-version-check -r requirements.txt
fi
cp "$HERE/native-helpers/sitecustomize.py" tools/python/Lib/site-packages/
touch tools/python tools/.sysdeps
VPY=tools/python/Scripts/python.exe

step "3/5 Your disc, extracted and checked"
mkdir -p disks
if ! cmp -s "$DISC" disks/SLUS-01040.bin; then
    echo "copying $(basename "$DISC")"
    cp "$DISC" disks/SLUS-01040.bin
fi
if ! make -j"$(nproc)" PYTHON="$PYTHON" VPYTHON=$VPY XDELTA=tools/xdelta/xdelta3-inplace > "$NATIVE/make.log" 2>&1; then
    tail -25 "$NATIVE/make.log"
    echo
    echo "The decompilation's build failed. If it says files don't match, your .bin isn't a clean"
    echo "Vagrant Story (USA) image (it must be unmodified: no Zenith, Randomizer or other patches)."
    exit 1
fi
tail -2 "$NATIVE/make.log"

# Without Merlose, the extras the player chose get their own build (rood-extras)
extras=()
[ "$MAXSTATS" = 1 ] || extras+=(--random-stat-items)
[ "$WHEEL" = 1 ] || extras+=(--spin-bonus-wheel)
EXTRAS=0
if [ "$MAXSTATS" = 1 ] || [ "$WHEEL" = 1 ]; then EXTRAS=1; fi
callo=()
[ "$MAXSTATS" = 1 ] || callo+=(--random-stat-items)
[ "$WHEEL" = 1 ] || callo+=(--spin-bonus-wheel)
callo_build=win64_callo
if [ "$BIGINV" = 1 ]; then  # the bigger bag (experimental)
    callo+=(--big-inventory container)
    callo_build=win64_callo_biginv
fi
mkdir -p "$PLAY/disks"
step "4/5 rood.exe (this is the long part)"
progress_build rood.exe $VPY pc/tools/build_boot.py --target windows
dist=()
if [ "$MERLOSE" = 1 ]; then
    step "4/5 rood-callo.exe, with Merlose"
    progress_build rood-callo.exe $VPY pc/tools/build_boot.py --target windows --callo "${callo[@]}"
    dist+=(--callo --callo-build "$callo_build")
elif [ "$EXTRAS" = 1 ]; then
    step "4/5 rood-extras.exe, the extras without Merlose"
    progress_build rood-extras.exe $VPY pc/tools/build_boot.py --target windows --extras "${extras[@]}"
    dist+=(--extras)
fi
step "5/5 The play folder"
if ! cmp -s disks/SLUS-01040.bin "$PLAY/disks/SLUS-01040.bin"; then
    cp disks/SLUS-01040.bin "$PLAY/disks/SLUS-01040.bin"
fi
$VPY pc/tools/windows_dist.py "$(cygpath -w "$PLAY")" "${dist[@]}"
if [ "$MERLOSE" != 1 ]; then
    rm -f "$PLAY/rood-callo.exe" "$PLAY/play-callo.bat"
fi
if [ "$MERLOSE" = 1 ] || [ "$EXTRAS" != 1 ]; then
    rm -f "$PLAY/rood-extras.exe" "$PLAY/play-extras.bat"
fi
echo "built from $(git log -1 --format=%h)"
