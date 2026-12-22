#!/bin/bash
# Build the lamp firmware (and the bootloader for its chip) from this checkout.
# usage: ./build.sh [gen] [bootloader] [app]        (default: app)
#   gen = (re)run slc generate first; needed once per fresh checkout and after changing the .slcp
# Tools come from the slt installation in <project>/tools/slt-bin, as in <project>/build.sh.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
PROJECT_DIR="${H2_DIR:-$(cd "$REPO/.." && pwd)}"
SLT="$PROJECT_DIR/tools/slt-bin/slt"
SDK_VERSION=2025.6.2
PART=EFR32MG24B220F1536IM48
JAVA_HOME_SLT="$("$SLT" where java21)"
JAVA_BIN="$(dirname "$(find "$JAVA_HOME_SLT" -name java -type f | head -1)")"
SLC_DIR="$("$SLT" where slc-cli)"
SDK_PATH="$("$SLT" where simplicity-sdk/$SDK_VERSION)"
export ARM_GCC_DIR="$("$SLT" where gcc-arm-none-eabi)"
CMAKE="$("$SLT" where cmake)/bin/cmake"
export NINJA_EXE_PATH="$("$SLT" where ninja)/ninja"
export POST_BUILD_EXE="$("$SLT" where commander)/commander"
export PATH="$JAVA_BIN:$SLC_DIR:$(dirname "$SLT"):$PATH"

GEN=0; TARGETS=()
for a in "$@"; do if [ "$a" = gen ]; then GEN=1; else TARGETS+=("$a"); fi; done
[ ${#TARGETS[@]} -eq 0 ] && TARGETS=(app)

for t in "${TARGETS[@]}"; do
    case "$t" in
    app)        DIR="$HERE";            SLCP=xiao_battery_lamp.slcp; NAME=xiao_battery_lamp ;;
    # The shared bootloader project, generated a second time for this chip into its own folder
    # so the H2 build of it (for the A410 chip) is left alone.
    bootloader) DIR="$HERE/bootloader"; SLCP="$REPO/bootloader/bootloader.slcp"; NAME=bootloader ;;
    *) echo "unknown target $t"; exit 1 ;;
    esac
    if [ $GEN = 1 ]; then
        slc configuration --sdk="$SDK_PATH" >/dev/null
        slc configuration --gcc-toolchain="$ARM_GCC_DIR" >/dev/null
        slc signature trust --sdk "$SDK_PATH" >/dev/null
        if [ "$t" = bootloader ]; then
            mkdir -p "$DIR"
            (cd "$DIR" && slc generate "$SLCP" -d "$DIR" --copy-proj-sources --with "$PART" --without EFR32MG24A410F1536IM48 --toolchain toolchain_gcc --output-type cmake --force)
        else
            (cd "$DIR" && slc generate "$SLCP" --with "$PART" --toolchain toolchain_gcc --output-type cmake --force)
        fi
    fi
    (cd "$DIR/cmake_gcc" && "$CMAKE" --preset project && "$CMAKE" --build --preset default_config)
    ls -l "$DIR/cmake_gcc/build/base/" | grep -E '\.(bin|ota|gbl|s37)$' || true
done
