#!/usr/bin/env bash
#
# packaging/make_appimage.sh - builds a 100% self-contained Linux x86_64 AppImage
# (GhostBabelRecomp-x86_64-<version>.AppImage) with bundled zig cc/c++, SDL2,
# gbrecomp, libgbrt.a, remaster sources, and the native 1-click Codec launcher.
#
# Zero host dependencies required by the end user (works on Steam Deck, Bazzite,
# Fedora Silverblue, clean Ubuntu/Debian/Arch without sudo).
# Strictly adheres to ADR-005: tools only, NEVER any ROM or game executable.
#
# Usage:  ./packaging/make_appimage.sh <version>

set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$REPO"

VERSION="${1:-}"
[ -n "$VERSION" ] || { echo "usage: $0 <version>   (e.g. 0.10.0)"; exit 2; }

bash tools/guard_copyright.sh || { echo "ABORTED: copyright guard failed."; exit 1; }

read_pin() {
  local sec="$1" key="$2"
  awk -v s="[$sec]" -v k="$key" '
    /^\[/ { in_s = ($0 == s); next }
    in_s && $1 == k && $2 == "=" { sub(/^[^=]*=[[:space:]]*/, ""); print; exit }
  ' pins.lock
}

ZIG_VER="$(read_pin appimage zig_version)"
ZIG_URL="$(read_pin appimage zig_url)"
ZIG_SHA="$(read_pin appimage zig_sha256)"
[ -n "$ZIG_VER" ] && [ -n "$ZIG_URL" ] && [ -n "$ZIG_SHA" ] || {
  echo "ERROR: [appimage] zig pins missing from pins.lock"; exit 1;
}

TOOLS_DIR="$REPO/.tools"
mkdir -p "$TOOLS_DIR"

# 1. Fetch pinned Zig portable compiler (MIT, ~47 MB)
ZIG_DIR="$TOOLS_DIR/zig-linux-x86_64-$ZIG_VER"
if [ ! -x "$ZIG_DIR/zig" ]; then
  echo "==> Downloading Zig $ZIG_VER..."
  ZIG_TAR="$TOOLS_DIR/zig-$ZIG_VER.tar.xz"
  curl -fsSL "$ZIG_URL" -o "$ZIG_TAR"
  GOT_SHA="$(sha256sum "$ZIG_TAR" | awk '{print $1}')"
  if [ "$GOT_SHA" != "$ZIG_SHA" ]; then
    rm -f "$ZIG_TAR"
    echo "ERROR: Zig SHA-256 mismatch (expected $ZIG_SHA, got $GOT_SHA)" >&2
    exit 1
  fi
  tar -xJf "$ZIG_TAR" -C "$TOOLS_DIR"
  rm -f "$ZIG_TAR"
fi
ZIG="$ZIG_DIR/zig"
ZIG_TARGET="x86_64-linux-gnu.2.31"
export ZIG_GLOBAL_CACHE_DIR="$TOOLS_DIR/.zig-cache"
export ZIG_LOCAL_CACHE_DIR="$TOOLS_DIR/.zig-cache"

# 2. Fetch appimagetool + type2 runtime (runs with --appimage-extract-and-run, zero FUSE needed)
APPIMAGETOOL="$TOOLS_DIR/appimagetool-x86_64.AppImage"
if [ ! -x "$APPIMAGETOOL" ]; then
  echo "==> Downloading appimagetool..."
  curl -fsSL "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage" \
    -o "$APPIMAGETOOL"
  chmod +x "$APPIMAGETOOL"
fi
APPIMAGE_RUNTIME="$TOOLS_DIR/runtime-x86_64"
if [ ! -f "$APPIMAGE_RUNTIME" ]; then
  echo "==> Downloading AppImage type2 runtime..."
  curl -fsSL "https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64" \
    -o "$APPIMAGE_RUNTIME"
fi

# 3. Locate engine runtime + SDL2 headers & shared library
RT_DIR=""
for cand in "$TOOLS_DIR/engine/runtime" "$REPO/runtime"; do
  [ -f "$cand/include/gbrt.h" ] && { RT_DIR="$cand"; break; }
done
[ -n "$RT_DIR" ] || { echo "ERROR: runtime dir not found (run ./bootstrap.sh first)"; exit 1; }
[ -x "$TOOLS_DIR/gbrecomp" ] || { echo "ERROR: .tools/gbrecomp missing (run ./bootstrap.sh first)"; exit 1; }

SDL_INC_DIR="$(pkg-config --variable=includedir sdl2 2>/dev/null || echo /usr/include)"
SDL_LIB_DIR="$(pkg-config --variable=libdir sdl2 2>/dev/null || echo /usr/lib)"
SDL_SO="$(find "$SDL_LIB_DIR" /usr/lib /usr/lib64 /usr/lib/x86_64-linux-gnu -maxdepth 2 -name 'libSDL2-2.0.so.0*' -type f 2>/dev/null | head -n 1 || true)"
[ -n "$SDL_SO" ] && [ -f "$SDL_SO" ] || { echo "ERROR: libSDL2-2.0.so.0 not found on build host"; exit 1; }

echo "==> Building ABI-matched libgbrt.a with zig ($ZIG_TARGET)..."
APPDIR="$REPO/packaging/dist/GhostBabelRecomp.AppDir"
rm -rf "$APPDIR"
mkdir -p \
  "$APPDIR/usr/bin" \
  "$APPDIR/usr/lib" \
  "$APPDIR/usr/include/SDL2" \
  "$APPDIR/usr/share/ghost-babel/remaster" \
  "$APPDIR/usr/share/ghost-babel/runtime" \
  "$APPDIR/usr/share/ghost-babel/profiles" \
  "$APPDIR/usr/share/ghost-babel/tools"

cp -L "$SDL_SO" "$APPDIR/usr/lib/libSDL2-2.0.so.0"
cp -rL "$SDL_INC_DIR/SDL2/." "$APPDIR/usr/include/SDL2/"
if [ -d /usr/include/x86_64-linux-gnu/SDL2 ]; then
  cp -rL /usr/include/x86_64-linux-gnu/SDL2/. "$APPDIR/usr/include/SDL2/"
fi

OBJ_RT="$TOOLS_DIR/.obj_zig_rt"
rm -rf "$OBJ_RT"; mkdir -p "$OBJ_RT/x11_inc"
if [ -d /usr/include/X11 ]; then
  cp -rL /usr/include/X11 "$OBJ_RT/x11_inc/X11"
fi
SDL_FLAGS=(-I"$APPDIR/usr/include/SDL2" -I"$APPDIR/usr/include" -I"$OBJ_RT/x11_inc" -DSDL2COMPAT_DISABLE_X11)

for f in "$RT_DIR"/src/*.c; do
  b="$(basename "${f%.c}")"
  [ "$b" = "gbrt_gameplay_mutation" ] && continue
  [ "$b" = "gbrt_native_patch" ] && continue
  "$ZIG" cc -target "$ZIG_TARGET" -std=gnu11 -O3 -DGB_HAS_SDL2 -DGB_PLATFORM_LINUX \
    -I"$RT_DIR/include" "${SDL_FLAGS[@]}" -c "$f" -o "$OBJ_RT/$b.o"
done

for f in "$RT_DIR/src/platform_sdl.cpp" \
         "$RT_DIR/vendor/imgui/imgui.cpp" \
         "$RT_DIR/vendor/imgui/imgui_draw.cpp" \
         "$RT_DIR/vendor/imgui/imgui_tables.cpp" \
         "$RT_DIR/vendor/imgui/imgui_widgets.cpp" \
         "$RT_DIR/vendor/imgui/backends/imgui_impl_sdl2.cpp" \
         "$RT_DIR/vendor/imgui/backends/imgui_impl_sdlrenderer2.cpp"; do
  b="$(basename "${f%.*}")"
  "$ZIG" c++ -target "$ZIG_TARGET" -std=c++20 -O3 -DGB_HAS_SDL2 -DGB_PLATFORM_LINUX \
    -I"$RT_DIR/include" -I"$RT_DIR/vendor/imgui" -I"$RT_DIR/vendor/imgui/backends" \
    "${SDL_FLAGS[@]}" -c "$f" -o "$OBJ_RT/$b.o"
done

"$ZIG" ar rcs "$APPDIR/usr/lib/libgbrt.a" "$OBJ_RT"/*.o

echo "==> Building native 1-click launcher with zig ($ZIG_TARGET)..."
IMGUI="$RT_DIR/vendor/imgui"
"$ZIG" c++ -target "$ZIG_TARGET" -std=c++17 -O2 \
  "${SDL_FLAGS[@]}" -I"$IMGUI" -I"$IMGUI/backends" \
  launcher/main.cpp launcher/platform_exec.cpp \
  "$IMGUI/imgui.cpp" "$IMGUI/imgui_draw.cpp" "$IMGUI/imgui_tables.cpp" "$IMGUI/imgui_widgets.cpp" \
  "$IMGUI/backends/imgui_impl_sdl2.cpp" "$IMGUI/backends/imgui_impl_sdlrenderer2.cpp" \
  -L"$APPDIR/usr/lib" -l:libSDL2-2.0.so.0 -Wl,-rpath,'$ORIGIN/../lib' -lpthread -ldl -lm \
  -o "$APPDIR/usr/bin/GhostBabelRecomp"
rm -rf "$OBJ_RT"

echo "==> Populating AppDir toolchain (ADR-005 whitelist)..."
cp "$TOOLS_DIR/gbrecomp" "$APPDIR/usr/bin/gbrecomp"
chmod +x "$APPDIR/usr/bin/gbrecomp"

# Bundle Zig binary + its lib/ (libc/libcxx headers + compiler-rt)
cp "$ZIG_DIR/zig" "$APPDIR/usr/bin/zig"
chmod +x "$APPDIR/usr/bin/zig"
cp -r "$ZIG_DIR/lib" "$APPDIR/usr/bin/lib"
# Trim non-x86_64/non-Linux std/libc arch directories if large? Keep intact for safety; SquashFS xz compresses well.

cp -r "$RT_DIR/." "$APPDIR/usr/share/ghost-babel/runtime/"
cp -r profiles/. "$APPDIR/usr/share/ghost-babel/profiles/"
cp build.sh Makefile pins.lock LICENSE README.md "$APPDIR/usr/share/ghost-babel/"
chmod +x "$APPDIR/usr/share/ghost-babel/build.sh"
cp tools/validate_rom.py tools/pick_profile.py "$APPDIR/usr/share/ghost-babel/tools/"
cp tools/gui/icon.png "$APPDIR/usr/share/ghost-babel/icon.png"

for f in remaster/*.c remaster/*.h; do
  cp "$f" "$APPDIR/usr/share/ghost-babel/remaster/"
done

# Desktop entry + icon + AppRun
cp tools/gui/icon.png "$APPDIR/ghost-babel-recomp.png"
ln -sf ghost-babel-recomp.png "$APPDIR/.DirIcon"

cat > "$APPDIR/ghost-babel-recomp.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Ghost Babel Recomp
Comment=Native Widescreen Recompilation Launcher for Metal Gear: Ghost Babel
Exec=GhostBabelRecomp
Icon=ghost-babel-recomp
Categories=Game;
Terminal=false
EOF

cat > "$APPDIR/AppRun" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export GB_APPDIR="$HERE"
export GB_DATA_DIR="${XDG_DATA_HOME:-$HOME/.local/share}/GhostBabelRecomp"
export LD_LIBRARY_PATH="$HERE/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$HERE/usr/bin/GhostBabelRecomp" "$@"
EOF
chmod +x "$APPDIR/AppRun"

echo "==> Checking ADR-005 compliance inside AppDir..."
if find "$APPDIR" -type f | grep -Ei '\.(gbc|gb|sav|rtc|exe|dll)$|baserom|ghost-babel-(remaster|authentic)' ; then
  echo "FAILED: forbidden ROM-derived material inside AppDir!" >&2
  exit 1
fi
echo "    ok   AppDir contains toolchain only"

OUT_APPIMAGE="$REPO/packaging/dist/GhostBabelRecomp-x86_64-$VERSION.AppImage"
rm -f "$OUT_APPIMAGE" "$OUT_APPIMAGE.sha256"
echo "==> Packing AppImage..."
ARCH=x86_64 "$APPIMAGETOOL" --appimage-extract-and-run --runtime-file "$APPIMAGE_RUNTIME" "$APPDIR" "$OUT_APPIMAGE"
chmod +x "$OUT_APPIMAGE"
( cd "$REPO/packaging/dist" && sha256sum "$(basename "$OUT_APPIMAGE")" > "$(basename "$OUT_APPIMAGE").sha256" )

echo
echo "artifact:  $OUT_APPIMAGE ($(du -h "$OUT_APPIMAGE" | cut -f1))"
echo "sha256:    $(awk '{print $1}' "$OUT_APPIMAGE.sha256")"
