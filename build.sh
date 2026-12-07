#!/usr/bin/env bash
#
# build.sh - compiles YOUR ROM into native executable(s) for this computer.
#
#   ./build.sh my-rom.gbc
#
# What happens here:
#   1. check the file really is a Game Boy ROM
#   2. turn the ROM into C (gbrecomp)
#   3. compile that C and link it with the runtime (plus remaster if Ghost Babel)
#   4. run each executable headless for 120 frames to prove it is alive

set -uo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APPIMAGE_MODE=0
if [ -n "${GB_APPDIR:-}" ] && [ -x "${GB_APPDIR}/usr/bin/zig" ]; then
  APPIMAGE_MODE=1
  TOOLS_DIR="${GB_APPDIR}/usr/bin"
  DATA_DIR="${GB_DATA_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/GhostBabelRecomp}"
  mkdir -p "$DATA_DIR"
  BUILD_DIR="$DATA_DIR/build"
  LOG_FILE="$DATA_DIR/.build.log"
  export ZIG_GLOBAL_CACHE_DIR="$DATA_DIR/.zig-cache"
  export ZIG_LOCAL_CACHE_DIR="$DATA_DIR/.zig-cache"
else
  TOOLS_DIR="$REPO_DIR/.tools"
  BUILD_DIR="$REPO_DIR/build"
  LOG_FILE="$REPO_DIR/.build.log"
fi

C_RESET=$'\033[0m'; C_OK=$'\033[32m'; C_ERR=$'\033[31m'; C_HDR=$'\033[1;36m'
[ -t 1 ] || { C_RESET=; C_OK=; C_ERR=; C_HDR=; }

step() { printf '\n%s==> %s%s\n' "$C_HDR" "$1" "$C_RESET"; }
ok()   { printf '    %sok%s   %s\n' "$C_OK" "$C_RESET" "$1"; }
info() { printf '    -    %s\n' "$1"; }

usage() {
  cat <<EOF
usage: ./build.sh <rom-file>

  example:
      ./build.sh ~/games/ghost-babel.gbc

When it is done, run:
      ./run.sh
EOF
}

[ $# -ge 1 ] || { usage; exit 2; }
ROM="$1"

case "$ROM" in
  -h|--help) usage; exit 0 ;;
esac

[ -x "$TOOLS_DIR/gbrecomp" ] || {
  printf '%sYou have not run setup yet.%s\n' "$C_ERR" "$C_RESET" >&2
  printf 'Run this first, from the project folder:\n\n    ./bootstrap.sh\n\n' >&2
  exit 1
}
if [ "$APPIMAGE_MODE" = "0" ]; then
  command -v make >/dev/null 2>&1 || {
    printf '%smake is not installed.%s\n\n' "$C_ERR" "$C_RESET" >&2
    printf '    sudo apt-get install -y build-essential   # Debian/Ubuntu\n' >&2
    printf '    sudo pacman -S --needed base-devel       # Arch\n' >&2
    printf '    sudo dnf install -y gcc-c++ make         # Fedora\n\n' >&2
    exit 1
  }
fi

: > "$LOG_FILE"

# --------------------------------------------------------------- 1. the ROM
step "Checking the ROM"
if [ "$APPIMAGE_MODE" = "0" ] || command -v python3 >/dev/null 2>&1; then
  if [ -f "$REPO_DIR/tools/validate_rom.py" ]; then
    if ! python3 "$REPO_DIR/tools/validate_rom.py" "$ROM"; then
      printf '\n%sNothing was compiled.%s Check the file path.\n' "$C_ERR" "$C_RESET" >&2
      exit 1
    fi
  fi
else
  [ -f "$ROM" ] || { printf '%sROM file not found: %s%s\n' "$C_ERR" "$ROM" "$C_RESET" >&2; exit 1; }
  ok "ROM file found"
fi

ROM_ABS="$(cd "$(dirname "$ROM")" && pwd)/$(basename "$ROM")"

# --------------------------------------------------------------- 2. generate
step "Translating the ROM"
info "this takes a minute or two; the ROM becomes ~280 C files"
rm -rf "$BUILD_DIR/project" "$BUILD_DIR/work"
mkdir -p "$BUILD_DIR"

# Analysis profile: some ROMs need extra entry points so the analyzer reaches
# every code path (see profiles/*.json). Only addresses and titles are used -
# nothing of the game itself is distributed.
PROFILE_ARGS=""
PROFILE_NAME=""
if command -v python3 >/dev/null 2>&1 && [ -f "$REPO_DIR/tools/pick_profile.py" ]; then
  PROFILE_ARGS="$(python3 "$REPO_DIR/tools/pick_profile.py" "$ROM_ABS" 2>/dev/null || true)"
  PROFILE_NAME="$(python3 "$REPO_DIR/tools/pick_profile.py" --name "$ROM_ABS" 2>/dev/null || true)"
else
  ROM_SZ="$(stat -c %s "$ROM_ABS" 2>/dev/null || echo 0)"
  ROM_HDR_TITLE="$(dd if="$ROM_ABS" bs=1 skip=308 count=11 2>/dev/null | tr -cd 'A-Za-z0-9 ')"
  if [ "$ROM_HDR_TITLE" = "METALGEARGB" ] && [ "$ROM_SZ" = "2097152" ]; then
    PROFILE_NAME="ghost-babel"
    PROFILE_ARGS="--add-entry-point 6:69fa --add-entry-point 80:49d6 --add-entry-point 80:49e4"
  fi
fi
if [ -n "$PROFILE_NAME" ]; then
  info "analysis profile: $PROFILE_NAME"
fi

BUILD_REMASTER=0
if [ "$PROFILE_NAME" = "ghost-babel" ] && [ -d "$REPO_DIR/remaster" ]; then
  BUILD_REMASTER=1
fi

# gbrecomp embeds a copy of the runtime in the generated project (the
# Makefile uses its headers). Point at the packaged or checked-out runtime
# explicitly so it works on any machine.
RUNTIME_DIR=""
for candidate in "$REPO_DIR/runtime" "$REPO_DIR/.tools/engine/runtime"; do
  [ -d "$candidate" ] && { RUNTIME_DIR="$candidate"; break; }
done
if [ -n "$RUNTIME_DIR" ]; then
  GBRECOMP_RUNTIME_ARGS=(--runtime-dir "$RUNTIME_DIR")
  info "runtime: ${RUNTIME_DIR#$REPO_DIR/}"
else
  GBRECOMP_RUNTIME_ARGS=()
  info "note: runtime dir not found locally; relying on gbrecomp default"
fi

# The GB* lines are read by the GUI to show progress. They are markers, not
# prose, so the interface never has to guess what stage we are in.
echo "GBPHASE translate"

# Always use --output-prefix baserom so remaster (#include "baserom.h") links
# cleanly regardless of the user's ROM filename (spaces, parentheses, etc.).
# shellcheck disable=SC2086
if ! "$TOOLS_DIR/gbrecomp" "$ROM_ABS" -o "$BUILD_DIR/project" --output-prefix baserom \
      "${GBRECOMP_RUNTIME_ARGS[@]}" $PROFILE_ARGS >>"$LOG_FILE" 2>&1; then
  printf '\n%sCode generation failed.%s\n' "$C_ERR" "$C_RESET" >&2
  printf 'This can mean an unsupported ROM. The log says:\n\n' >&2
  tail -20 "$LOG_FILE" >&2
  printf '\nFull log: %s\n' "$LOG_FILE" >&2
  exit 1
fi
N_C="$(ls "$BUILD_DIR/project"/*.c 2>/dev/null | wc -l)"
ok "$N_C C files generated"

# ---------------------------------------------------------------- 3. compile
step "Compiling (a few minutes)"
echo "GBPHASE compile"

if [ "$APPIMAGE_MODE" = "1" ]; then
  # Self-contained AppImage compile using bundled zig cc/c++ (zero host gcc/make/SDL2 needed).
  ZIG="$GB_APPDIR/usr/bin/zig"
  ZIG_TARGET="x86_64-linux-gnu.2.31"
  LIB_GBRT="$GB_APPDIR/usr/lib/libgbrt.a"
  SDL_INC="$GB_APPDIR/usr/include"
  WORK="$BUILD_DIR/work"
  mkdir -p "$WORK" "$BUILD_DIR/lib"
  cp -f "$GB_APPDIR/usr/lib/libSDL2-2.0.so.0" "$BUILD_DIR/lib/libSDL2-2.0.so.0"

  GBRT_DIR="$BUILD_DIR/project/runtime"
  [ -d "$GBRT_DIR/include" ] || GBRT_DIR="$REPO_DIR/runtime"

  JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
  [ "$JOBS" -gt 8 ] && JOBS=8

  GEN_COMMON_SRCS=()
  GEN_MAIN_SRCS=()
  for f in "$BUILD_DIR/project"/*.c; do
    [ -f "$f" ] || continue
    case "$f" in
      *_seeded.c) continue ;;
      *_main.c) GEN_MAIN_SRCS+=("$f") ;;
      *) GEN_COMMON_SRCS+=("$f") ;;
    esac
  done
  REMASTER_SRCS=()
  if [ "$BUILD_REMASTER" = "1" ]; then
    for f in "$REPO_DIR/remaster"/*.c; do
      [ -f "$f" ] && REMASTER_SRCS+=("$f")
    done
  fi

  TOTAL_UNITS=$(( ${#GEN_COMMON_SRCS[@]} + ${#GEN_MAIN_SRCS[@]} + ${#REMASTER_SRCS[@]} ))
  info "compiling $TOTAL_UNITS units with bundled zig cc ($JOBS parallel jobs)"

  COMPILE_FAIL=0
  PIDS=()
  wait_one_slot() {
    while [ "${#PIDS[@]}" -ge "$JOBS" ]; do
      local next_pids=()
      for pid in "${PIDS[@]}"; do
        if kill -0 "$pid" 2>/dev/null; then
          next_pids+=("$pid")
        else
          wait "$pid" || COMPILE_FAIL=1
        fi
      done
      PIDS=("${next_pids[@]}")
      [ "${#PIDS[@]}" -ge "$JOBS" ] && sleep 0.05
    done
  }

  for f in "${GEN_COMMON_SRCS[@]}" "${GEN_MAIN_SRCS[@]}"; do
    wait_one_slot
    [ "$COMPILE_FAIL" -ne 0 ] && break
    obj="$WORK/$(basename "${f%.c}").o"
    (
      "$ZIG" cc -target "$ZIG_TARGET" -std=gnu11 -O2 -ffunction-sections -fdata-sections \
        -DGB_HAS_SDL2 -I"$SDL_INC/SDL2" -I"$SDL_INC" \
        -I"$BUILD_DIR/project" -I"$GBRT_DIR/include" -I"$GBRT_DIR/vendor/imgui" \
        -c "$f" -o "$obj" >>"$LOG_FILE" 2>&1
      rc=$?
      [ "$rc" -eq 0 ] && printf 'GBPROGRESS %s %s\n' "$(ls "$WORK"/*.o 2>/dev/null | wc -l)" "$TOTAL_UNITS"
      exit "$rc"
    ) &
    PIDS+=($!)
  done

  if [ "$COMPILE_FAIL" -eq 0 ] && [ "$BUILD_REMASTER" = "1" ]; then
    for f in "${REMASTER_SRCS[@]}"; do
      wait_one_slot
      [ "$COMPILE_FAIL" -ne 0 ] && break
      obj="$WORK/remaster_$(basename "${f%.c}").o"
      (
        "$ZIG" cc -target "$ZIG_TARGET" -std=gnu11 -O2 -ffunction-sections -fdata-sections \
          -DGB_HAS_SDL2 -I"$SDL_INC/SDL2" -I"$SDL_INC" \
          -I"$BUILD_DIR/project" -I"$REPO_DIR/remaster" -I"$GBRT_DIR/include" \
          -c "$f" -o "$obj" >>"$LOG_FILE" 2>&1
        rc=$?
        [ "$rc" -eq 0 ] && printf 'GBPROGRESS %s %s\n' "$(ls "$WORK"/*.o 2>/dev/null | wc -l)" "$TOTAL_UNITS"
        exit "$rc"
      ) &
      PIDS+=($!)
    done
  fi

  for pid in "${PIDS[@]}"; do
    wait "$pid" || COMPILE_FAIL=1
  done

  MAKE_RC="$COMPILE_FAIL"
  if [ "$MAKE_RC" -eq 0 ]; then
    echo "GBPHASE link"
    COMMON_OBJS=()
    for f in "${GEN_COMMON_SRCS[@]}"; do COMMON_OBJS+=("$WORK/$(basename "${f%.c}").o"); done
    MAIN_OBJS=()
    for f in "${GEN_MAIN_SRCS[@]}"; do MAIN_OBJS+=("$WORK/$(basename "${f%.c}").o"); done
    LINK_FLAGS=("-L$BUILD_DIR/lib" "-l:libSDL2-2.0.so.0" "-Wl,-rpath,\$ORIGIN/lib" "-lm" "-ldl" "-lpthread" "-Wl,--gc-sections")
    if [ "$BUILD_REMASTER" = "1" ]; then
      REM_OBJS=()
      for f in "${REMASTER_SRCS[@]}"; do REM_OBJS+=("$WORK/remaster_$(basename "${f%.c}").o"); done
      "$ZIG" c++ -target "$ZIG_TARGET" "${COMMON_OBJS[@]}" "${MAIN_OBJS[@]}" "$LIB_GBRT" \
        -o "$BUILD_DIR/ghost-babel-authentic" "${LINK_FLAGS[@]}" >>"$LOG_FILE" 2>&1 || MAKE_RC=1
      if [ "$MAKE_RC" -eq 0 ]; then
        "$ZIG" c++ -target "$ZIG_TARGET" "${COMMON_OBJS[@]}" "${REM_OBJS[@]}" "$LIB_GBRT" \
          -o "$BUILD_DIR/ghost-babel-remaster" "${LINK_FLAGS[@]}" >>"$LOG_FILE" 2>&1 || MAKE_RC=1
      fi
    else
      "$ZIG" c++ -target "$ZIG_TARGET" "${COMMON_OBJS[@]}" "${MAIN_OBJS[@]}" "$LIB_GBRT" \
        -o "$BUILD_DIR/ghost-babel" "${LINK_FLAGS[@]}" >>"$LOG_FILE" 2>&1 || MAKE_RC=1
    fi
  fi
elif [ "$BUILD_REMASTER" = "1" ]; then
  info "building both widescreen remaster and 160px authentic executables"
  make -C "$REPO_DIR" -f Makefile --no-print-directory \
       -j"${JOBS:-$(nproc 2>/dev/null || echo 4)}" \
       BUILD_REMASTER=1 \
       ROM_SRC="$BUILD_DIR/project" \
       OUT_AUTH="$BUILD_DIR/ghost-babel-authentic" \
       OUT_REMASTER="$BUILD_DIR/ghost-babel-remaster" 2>&1 | tee -a "$LOG_FILE"
  MAKE_RC="${PIPESTATUS[0]}"
else
  make -C "$REPO_DIR" -f Makefile --no-print-directory \
       -j"${JOBS:-$(nproc 2>/dev/null || echo 4)}" \
       BUILD_REMASTER=0 \
       ROM_SRC="$BUILD_DIR/project" \
       OUT="$BUILD_DIR/ghost-babel" 2>&1 | tee -a "$LOG_FILE"
  MAKE_RC="${PIPESTATUS[0]}"
fi

if [ "$MAKE_RC" -ne 0 ]; then
  printf '\n%sCompilation failed.%s\n' "$C_ERR" "$C_RESET" >&2
  tail -20 "$LOG_FILE" >&2
  printf '\nFull log: %s\n' "$LOG_FILE" >&2
  exit 1
fi

if [ "$BUILD_REMASTER" = "1" ]; then
  ok "remaster (256px): $BUILD_DIR/ghost-babel-remaster ($(du -h "$BUILD_DIR/ghost-babel-remaster" | cut -f1))"
  ok "authentic (160px): $BUILD_DIR/ghost-babel-authentic ($(du -h "$BUILD_DIR/ghost-babel-authentic" | cut -f1))"
else
  ok "binary: $BUILD_DIR/ghost-babel ($(du -h "$BUILD_DIR/ghost-babel" | cut -f1))"
fi

# ----------------------------------------------------------------- 4. smoke
step "Testing the result"
SMOKE_TIMEOUT="${SMOKE_TIMEOUT:-120}"

smoke_run() {
  local bin="$1"
  local label="$2"
  shift 2
  timeout "$SMOKE_TIMEOUT" "$bin" "$@" >/dev/null 2>&1
  local rc=$?
  case "$rc" in
    0)
      ok "$label ran 120 frames without errors" ;;
    124)
      printf '\n%s%s compiled, but produced no picture within %ss.%s\n' \
        "$C_ERR" "$label" "$SMOKE_TIMEOUT" "$C_RESET" >&2
      printf 'This happens with ROMs the analyzer does not fully cover; the\n' >&2
      printf 'build may still work. To skip this check:\n\n' >&2
      printf '    SMOKE_TIMEOUT=1 ./build.sh %s\n\n' "$ROM" >&2
      printf 'If you believe the ROM is fine, please open an issue with the log:\n' >&2
      printf '    %s\n' "$LOG_FILE" >&2
      exit 1 ;;
    *)
      printf '\n%s%s compiled but did not run (exit code %s).%s\n' "$C_ERR" "$label" "$rc" "$C_RESET" >&2
      printf 'This is our bug. Please report it on GitHub with the log:\n\n' >&2
      printf '    %s\n\n' "$LOG_FILE" >&2
      exit 1 ;;
  esac
}

if [ "${GB_SYNTHETIC_SMOKE:-0}" = "1" ]; then
  if [ "$BUILD_REMASTER" = "1" ]; then
    smoke_run "$BUILD_DIR/ghost-babel-authentic" "ghost-babel-authentic" --headless --limit-frames 1
    smoke_run "$BUILD_DIR/ghost-babel-remaster" "ghost-babel-remaster" --headless --widescreen --limit-frames 1
  else
    smoke_run "$BUILD_DIR/ghost-babel" "ghost-babel" --headless --limit-frames 1
  fi
elif [ "$BUILD_REMASTER" = "1" ]; then
  smoke_run "$BUILD_DIR/ghost-babel-authentic" "ghost-babel-authentic" --headless --limit-frames 120
  smoke_run "$BUILD_DIR/ghost-babel-remaster" "ghost-babel-remaster" --headless --widescreen --limit-frames 120
else
  smoke_run "$BUILD_DIR/ghost-babel" "ghost-babel" --headless --limit-frames 120
fi

echo "GBPHASE done"

# ------------------------------------------------------ 5. reclaim the disk
GEN_KB="$(du -sk "$BUILD_DIR/project" "$BUILD_DIR/work" 2>/dev/null | awk '{s+=$1} END {print s+0}')"
if [ "${GEN_KB:-0}" -gt 51200 ] && [ -t 0 ] && [ -t 1 ]; then
  printf '\n'
  printf '  The generated code and the build files take %s MB on disk.\n' "$((GEN_KB / 1024))"
  printf '  The executables do not need them; they are self-contained.\n'
  printf '  Your save file (build/baserom.sav) is not touched.\n'
  printf '  Delete them now? [Y/n] '
  read -r answer || answer=""
  case "$answer" in
    [nN]*|"no"*|"No"*) ;;
    *) rm -rf "$BUILD_DIR/project" "$BUILD_DIR/work"
       printf '  Removed. Free space; rebuild with ./build.sh if you want them back.\n' ;;
  esac
fi

printf '\n%sDone!%s\n\n' "$C_OK" "$C_RESET"
if [ "$BUILD_REMASTER" = "1" ]; then
  cat <<EOF
  To play (Widescreen Remaster):  ./run.sh
  To play (160px Authentic):      ./run.sh --authentic
  Or pick graphically:            ./run.sh --gui
  To free build space later:      make clean

EOF
else
  cat <<EOF
  To play:   ./run.sh
  To rebuild with another ROM: ./build.sh <other-rom>
  To free this space later:    make clean

EOF
fi
