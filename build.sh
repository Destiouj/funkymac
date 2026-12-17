#!/bin/sh
set -eu
cd "$(dirname "$0")"

version=$(tools/version.sh)

case "${1:-ppc}" in
    host)
        cmake -S . -B build/host -G Ninja
        cmake --build build/host
        ./build/host/test_funkymac
        ;;
    ppc)
        . toolchain/find.sh
        tc=$RETRO68/powerpc-apple-macos/cmake/retroppc.toolchain.cmake
        cmake -S . -B build/ppc -G Ninja -DCMAKE_TOOLCHAIN_FILE="$tc"
        cmake --build build/ppc
        mkdir -p build/ppc/dist
        cp build/ppc/FunkyMac.bin "build/ppc/dist/FunkyMac-$version.app.bin"
        python3 tools/binhex.py "build/ppc/dist/FunkyMac-$version.app.bin" "build/ppc/dist/FunkyMac-$version.hqx"
        python3 tools/binhex.py --compare "build/ppc/dist/FunkyMac-$version.hqx" "build/ppc/dist/FunkyMac-$version.app.bin"
        echo "Built build/ppc/dist/FunkyMac-$version.app.bin and .hqx"
        ;;
    *)
        echo "usage: $0 [host|ppc]" >&2
        exit 2
        ;;
esac
