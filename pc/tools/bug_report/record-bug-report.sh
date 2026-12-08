#!/usr/bin/env bash
# Record a bug report (rood-boi for Linux): ./record-bug-report.sh in the play folder.
#
# The game runs as usual while it records your button presses. You play on COPIES of your saves
# and settings, so nothing you do while recording changes your own saves. When you close the game
# window, one file is made in the bug-reports folder (a .zip, or a .tar.gz if `zip` isn't
# installed): attach it to your GitHub issue. With it we can replay what you did and see the bug.
#
# It holds: the recording (your button presses), copies of your saves and settings as they were
# when you started, the game's log (with timing lines, for slowdowns) and a short info file (which
# game file, Linux version, graphics card). Your user name is taken out of them.
#
# (pc/tools/bug_report/record-bug-report.sh in the source; pc/tools/replay_report.py replays it.
#  ./record-bug-report.sh rood-callo picks the game without asking; --no-wait skips the closing
#  pause and the file manager, for tests.)
set -u
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 1
ROOT=$PWD
NOWAIT=0
EXE=""
for a in "$@"; do
    case "$a" in
        --no-wait) NOWAIT=1 ;;
        *) EXE=$a ;;
    esac
done

say() { printf '%s\n' "${1:-}"; }
finish() {
    [ "$NOWAIT" = 1 ] || { say; read -r -p "Press Enter to close" _ || true; }
    exit "$1"
}
problem() { say; say "PROBLEM: $1"; finish 1; }
full() { case "$1" in /*) printf '%s' "$1" ;; *) printf '%s' "$ROOT/$1" ;; esac; }

say "=== Record a bug report ==="
say

# --- Which game ---
names=(); labels=()
for g in "rood|the game" "rood-callo|the game with Merlose" "rood-extras|the game with the extras (without Merlose)"; do
    if [ -x "$ROOT/${g%%|*}" ]; then names+=("${g%%|*}"); labels+=("${g#*|}"); fi
done
if [ -n "$EXE" ]; then
    [ -x "$ROOT/$EXE" ] || problem "There is no $EXE in this folder."
elif [ ${#names[@]} = 0 ]; then
    problem "There is no rood in this folder. Run this from the folder the builder made."
elif [ ${#names[@]} = 1 ]; then
    EXE=${names[0]}
else
    say "Which one shows the bug?"
    for i in "${!names[@]}"; do say "  $((i + 1)) = ${labels[$i]} (${names[$i]})"; done
    while [ -z "$EXE" ]; do
        read -r -p "Type its number and press Enter: " n || problem "No answer."
        if [[ "$n" =~ ^[0-9]+$ ]] && [ "$n" -ge 1 ] && [ "$n" -le ${#names[@]} ]; then EXE=${names[$((n - 1))]}; fi
    done
fi

# --- The session folder: start/ = your saves and settings now (they go into the report), play/ = copies to play on
stamp=$(date +%Y-%m-%d_%H-%M-%S)
reports="$ROOT/bug-reports"
session="$reports/session-$stamp"
report="$session/report"
start="$report/start"
play="$session/play"
mkdir -p "$start" "$play" || problem "Can't make $session"

settings_file=$(full "${ROOD_SETTINGS:-pc/user/settings.cfg}")
setting() {  # the game's reading rules: "key value"; "default" or nothing = the built-in path
    local v=""
    [ -f "$settings_file" ] || return 0
    v=$(awk -v k="$1" '$1 == k { $1 = ""; sub(/^[ \t]+/, ""); v = $0 } END { print v }' "$settings_file" | sed 's/[ \t\r]*$//')
    case "$v" in \"*\") v=${v#\"}; v=${v%\"} ;; esac
    [ "$v" = default ] && v=""
    printf '%s' "$v"
}

info=()
native=1
[ "$(setting native_saves)" = 0 ] && native=0
save_root=$(setting save_dir)
[ -n "$save_root" ] || save_root=pc/save/saves
info+=("saves: $([ $native = 1 ] && echo native || echo card)")

say "Copying your saves (you play on the copies; your own saves stay as they are)..."
declare -A import
for slot in 1 2; do
    card_name=$(setting "card$slot")
    [ -n "$card_name" ] || card_name="pc/save/card$slot.mcd"
    card=$(full "$card_name")
    has_card=no
    if [ -f "$card" ]; then
        has_card=yes
        cp -p "$card" "$start/card$slot.mcd"
        for f in "$card".*; do  # what is kept beside it (<card>.container<N>, <card>.bigbag<N>)
            [ -f "$f" ] && cp -p "$f" "$start/card$slot.mcd${f#"$card"}"
        done
    fi
    info+=("card$slot: $has_card")
    if [ $native = 1 ]; then
        dir=$(full "$save_root/slot$slot")  # one file per save (.rsav, the bigger bag's .bigbag...)
        if [ -d "$dir" ]; then
            mkdir -p "$start/saves"
            cp -rp "$dir" "$start/saves/slot$slot"
        fi
        # The game takes the card's saves into the folder once (imported.txt lists the cards it took):
        # if that hasn't happened yet, it happens at the start of the recording too.
        import[$slot]=no
        if [ $has_card = yes ] && ! { [ -f "$dir/imported.txt" ] && tr -d '\r' < "$dir/imported.txt" | grep -qxF "$card_name"; }; then
            import[$slot]=yes
        fi
        info+=("import$slot: ${import[$slot]}")
    fi
done
if [ -f "$settings_file" ]; then
    cp -p "$settings_file" "$report/settings.cfg"
    cp -p "$settings_file" "$play/settings.cfg"
    info+=("settings: yes")
else
    info+=("settings: no (first start: the game's defaults)")
fi
cp -rp "$start/." "$play/"

# --- Play ---
unset ROOD_CARD1 ROOD_CARD2 ROOD_SAVE_DIR ROOD_SAVE_IMPORT1 ROOD_SAVE_IMPORT2 ROOD_REPLAY
for slot in 1 2; do
    if [ $native = 0 ]; then
        export "ROOD_CARD$slot=$play/card$slot.mcd"
    elif [ "${import[$slot]}" = yes ]; then
        export "ROOD_SAVE_IMPORT$slot=$play/card$slot.mcd"
    fi
done
if [ $native = 1 ]; then export ROOD_SAVE_DIR="$play/saves"; mkdir -p "$ROOD_SAVE_DIR"; fi
export ROOD_SETTINGS="$play/settings.cfg" ROOD_RECORD="$report/recording.rec" ROOD_PERF=1
export ROOD_RENDERER="${ROOD_RENDERER:-vulkan}" ROOD_GI="${ROOD_GI:-1}"
# (as play.sh: the NVIDIA card on laptops with two GPUs)
if [[ "${ROOD_GPU:-}" != integrated && -e /proc/driver/nvidia/version ]]; then
    export __NV_PRIME_RENDER_OFFLOAD=1 __GLX_VENDOR_LIBRARY_NAME=nvidia
    nvidia_egl=/usr/share/glvnd/egl_vendor.d/10_nvidia.json
    if [[ -e $nvidia_egl && -z "${__EGL_VENDOR_LIBRARY_FILENAMES:-}" ]]; then
        export __EGL_VENDOR_LIBRARY_FILENAMES=$nvidia_egl
    fi
fi
mkdir -p "$ROOT/pc/build/boot"
game_args=(--window --skip-movies)

say
say "Starting $EXE. Play until the bug happens (from the title screen: Continue and load"
say "your save, or New Game), then close the game window. Everything you press is recorded."
say "Saves you make now go to the copies and are not kept."
started=$(date '+%Y-%m-%d %H:%M:%S %z')
"$ROOT/$EXE" "${game_args[@]}" 2> "$session/rood.log"
exit_code=$?
ended=$(date '+%Y-%m-%d %H:%M:%S %z')

# --- The report ---
say
say "Making the bug report..."
hide_user() {  # your user name out of what goes into the report
    local user=${USER:-$(id -un 2>/dev/null)}
    local expr=('s#/home/[^/[:space:]"]*#/home/<user>#g')
    if [ -n "${HOME:-}" ] && [ "$HOME" != / ]; then
        expr=("s#$(printf '%s' "$HOME" | sed 's/[]#.*^$[\\/]/\\&/g')#/home/<user>#g" "${expr[@]}")
    fi
    if [ "${2:-}" != paths ] && [ ${#user} -ge 3 ]; then
        expr+=("s#\\b$(printf '%s' "$user" | sed 's/[]#.*^$[\\/]/\\&/g')\\b#<user>#g")
    fi
    local args=()
    for e in "${expr[@]}"; do args+=(-e "$e"); done
    sed "${args[@]}" "$1" > "$1.tmp" && mv "$1.tmp" "$1"
}
cp "$session/rood.log" "$report/rood.log" 2>/dev/null || : > "$report/rood.log"
hide_user "$report/rood.log"
[ -f "$report/settings.cfg" ] && hide_user "$report/settings.cfg" paths

{
    say "rood-boi bug report (record-bug-report.sh)"
    say "exe: $EXE"
    say "exe size: $(stat -c %s "$ROOT/$EXE")"
    say "exe sha256: $(sha256sum "$ROOT/$EXE" | cut -d' ' -f1)"
    say "exe date: $(date -r "$ROOT/$EXE" '+%Y-%m-%d %H:%M:%S')"
    if [ -f "$ROOT/build-info.txt" ]; then
        while IFS= read -r l; do [ -n "$l" ] && say "build $l"; done < "$ROOT/build-info.txt"
    fi
    say "args: ${game_args[*]}"
    say "started: $started"
    say "ended: $ended"
    say "exit code: $exit_code"
    if [ -f "$report/recording.rec" ]; then
        last=$(tail -n 1 "$report/recording.rec")
        if [[ "$last" =~ ^E\ ([0-9]+) ]]; then
            say "recording vsyncs: ${BASH_REMATCH[1]} (about $((BASH_REMATCH[1] / 60)) s)"
        fi
    else
        say "recording: missing"
    fi
    for l in "${info[@]}"; do say "$l"; done
    say "linux: $(. /etc/os-release 2>/dev/null; printf '%s' "${PRETTY_NAME:-?}"), kernel $(uname -r) $(uname -m)"
    say "memory: $(awk '/MemTotal/ { printf "%.1f GB", $2 / 1048576 }' /proc/meminfo 2>/dev/null)"
    say "cpu: $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | cut -d: -f2- | sed 's/^ *//')"
    if command -v lspci > /dev/null; then
        lspci 2>/dev/null | grep -Ei 'vga|3d|display' | while IFS= read -r l; do say "graphics card: ${l#* }"; done
    fi
    gpu=$(grep -m1 -E '^(\[vk\] .+, Vulkan [0-9]|\[gl\] .+, OpenGL )' "$report/rood.log")
    [ -n "$gpu" ] && say "game's gpu line: $gpu"
    env | grep '^ROOD_' | sort | while IFS= read -r l; do
        case "${l%%=*}" in
            ROOD_RPC|ROOD_RPC_TOKEN_FILE|ROOD_RECORD|ROOD_SETTINGS|ROOD_SAVE_DIR|ROOD_SAVE_IMPORT1|ROOD_SAVE_IMPORT2|ROOD_CARD1|ROOD_CARD2) ;;
            *) say "env ${l%%=*}: ${l#*=}" ;;
        esac
    done
} > "$report/info.txt"
hide_user "$report/info.txt"

if command -v zip > /dev/null; then
    out="$reports/report-$stamp.zip"
    (cd "$report" && zip -qr "$out" .)
else
    out="$reports/report-$stamp.tar.gz"
    tar -czf "$out" -C "$report" .
fi
[ -s "$out" ] || problem "The report could not be made. The files are in $session"
rm -rf "$session"

say
[ "$exit_code" = 0 ] || say "(The game stopped with an error, code $exit_code: that is in the report too.)"
say "Done! Your bug report is:"
say "  $out"
say
say "Attach this file to your GitHub issue (drag it into the comment box), and"
say "write what went wrong and roughly when."
if [ "$NOWAIT" != 1 ] && command -v xdg-open > /dev/null; then
    xdg-open "$reports" > /dev/null 2>&1 &
fi
finish 0
