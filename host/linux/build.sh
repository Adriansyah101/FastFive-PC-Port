#!/bin/sh
set -e
cd "$(dirname "$0")/.."
game=${1:-fastfive}
kind=${BUILD:-plain}
for tool in gcc cmake; do
    command -v $tool >/dev/null || { echo "no $tool (Debian, Ubuntu: apt install gcc-multilib cmake ninja-build)"; exit 1; }
done
if command -v ninja >/dev/null; then gen=Ninja; bin=../build/cmake/linux-$game-$kind
else gen="Unix Makefiles"; bin=../build/cmake/linux-$game-$kind-make; fi
icon=OFF
[ -n "$NOICON" ] && icon=ON
cmake -S . -B "$bin" -G "$gen" -DFASTFIVE_GAME="$game" -DFASTFIVE_BUILD="$kind" -DFASTFIVE_NOICON=$icon -DFASTFIVE_OUT_DIR=
cmake --build "$bin"
