#!/usr/bin/env bash
# ROM-free Linux / SteamOS AppImage of Mega Man 2 (cycle backend, all preloaded
# mods), built through the engine's shared packager. No publishing.
#
#   bash tools/build-linux.sh --rom "Mega Man 2 (USA).nes" [--version X.Y.Z] [--jobs N]
#
# The ROM is read at build time only; the AppImage never contains it. Put your
# own ROM beside the AppImage (or pick it in the launcher). Build on a distro at
# least as old as the oldest target (Ubuntu 22.04 / glibc 2.35 runs on every
# SteamOS 3 release) with SDL2 >= 2.28 for the Steam Deck controller.
set -euo pipefail
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NES_ENGINE="$REPO/nesrecomp"
APP_NAME="Mega Man 2"
CMAKE_TARGET="MegaMan2Recomp"
RELEASE_SLUG="MegaMan2Recomp"
ROM_EXTS="nes"
PROD_CMAKE_FLAGS=()
DEBUG_CMAKE_FLAGS=(-DNESRECOMP_DEBUG_RINGS=ON -DNESRECOMP_DEBUG_TCP=ON)
EXTRA_ARGS=""
REGEN_CMD=""
PREBUILD_CMD=""
POSTBUILD_CMD=""
NESRECOMP_BUILD_DIR="${NESRECOMP_BUILD_DIR:-$REPO/build_linux_release}"
source "$NES_ENGINE/tools/build_cycle_linux.sh"
