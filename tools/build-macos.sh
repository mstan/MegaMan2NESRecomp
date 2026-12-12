#!/usr/bin/env bash
# Title policy only; platform orchestration belongs to the pinned engine.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
NES_ENGINE="${NESRECOMP_ROOT:-$REPO/nesrecomp}"
APP_NAME="MegaMan2"
CMAKE_TARGET="MegaMan2Recomp"
ROM_EXTS="nes"
EXTRA_ARGS=""
REGEN_CMD=""
PREBUILD_CMD=""
POSTBUILD_CMD=""
PROD_CMAKE_FLAGS=()
DEBUG_CMAKE_FLAGS=( -DNESRECOMP_DEV_UI=ON )
BUNDLE_ID="com.mstan.megaman2recomp"
nes_platform_configure() {
    if [ -z "${NESRECOMP_ROM:-}" ] && [ -f "$REPO/Mega Man 2 (USA).nes" ]; then
        NESRECOMP_ROM="$REPO/Mega Man 2 (USA).nes"
    fi
    [ -f "${NESRECOMP_ROM:-}" ] || { echo 'Supply Mega Man 2 (USA).nes with --rom PATH.' >&2; exit 2; }
    NESRECOMP_ROM="$(cd "$(dirname "$NESRECOMP_ROM")" && pwd)/$(basename "$NESRECOMP_ROM")"
}
nes_platform_stage() {
    local destination="$1" BUILT_DIR="$2"
    link_resources_to_executable_dir "$destination"
    bundle_sdl3_for_sdl2_compat "$destination" "$BUILT_DIR"
}
# The runner reads and writes beside the executable (config.ini, mods state)
# and also through SDL_GetBasePath(), which is Contents/Resources inside a
# .app (assets, box art, shaders, save states). Make both name one folder.
link_resources_to_executable_dir() {
    local resources="$1/../Resources"
    rmdir "$resources"
    ln -s MacOS "$resources"
}
# Homebrew's sdl2 is sdl2-compat, which dlopens SDL3 at run time; dylibbundler
# cannot see that, so ship SDL3 where sdl2-compat looks (@executable_path).
bundle_sdl3_for_sdl2_compat() {
    local destination="$1" BUILT_DIR="$2"
    otool -L "$BUILT_DIR/$CMAKE_TARGET" | grep -q 'sdl2-compat' || return 0
    local sdl3
    sdl3="$(pkg-config --variable=libdir sdl3 2>/dev/null)/libSDL3.0.dylib"
    [ -f "$sdl3" ] || { echo "sdl2-compat needs SDL3, but $sdl3 is missing (brew install sdl3)" >&2; exit 1; }
    cp "$sdl3" "$destination/libSDL3.dylib"
}
source "$NES_ENGINE/tools/build_cycle_macos.sh" "$@"
