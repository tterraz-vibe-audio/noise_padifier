#!/bin/sh
# Noise Padifier - build everything from Linux.
#   ./build.sh            DSP tests, Windows (VST3, CLAP), Linux (VST3, CLAP, LV2)
#   ./build.sh windows    DSP tests + Windows only
#   BENCH=1 ./build.sh    also prints the cost of the DSP
# Copyright (C) 2026 Padifier authors - SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")"
JOBS=${JOBS:-7}
[ -d dpf/dgl ] || git clone --recursive https://github.com/DISTRHO/DPF.git dpf
# DPF version used and tested; local fixes in patches/ (applied once)
git -C dpf checkout -q 4238e1c7f0351bbe488d79f0899c540543ac7583 2>/dev/null || true
for p in patches/*.patch; do
    git -C dpf apply --reverse --check "../$p" 2>/dev/null || git -C dpf apply "../$p"
done

mkdir -p build
DPF_INC="-Iplugin -Idpf/distrho -Idpf/dgl -DDISTRHO_PLUGIN_TARGET_EXPORT -DDISTRHO_IS_STANDALONE=0 -DDGL_USE_FILE_BROWSER"
BENCH_ARG=${BENCH:+--bench}
echo "== Impulse response and DSP tests, strict floating point"
gcc -O2 -c plugin/pffft/pffft.c -o build/pffft.o
g++ -O2 -std=gnu++17 -Iplugin tests/test_ir.cpp build/pffft.o -o build/test_ir -lpthread
./build/test_ir $BENCH_ARG
g++ -O2 -std=gnu++17 $DPF_INC tests/test_dsp.cpp build/pffft.o -o build/test_dsp -lpthread
./build/test_dsp $BENCH_ARG
echo "== Impulse response and DSP tests, options of the plugin (DPF: -O3 -ffast-math)"
FAST="-O3 -ffast-math -mtune=generic -msse -msse2 -mfpmath=sse"
gcc $FAST -c plugin/pffft/pffft.c -o build/pffft_fast.o
g++ $FAST -std=gnu++17 -Iplugin tests/test_ir.cpp build/pffft_fast.o -o build/test_ir_fast -lpthread
./build/test_ir_fast
g++ $FAST -std=gnu++17 $DPF_INC tests/test_dsp.cpp build/pffft_fast.o -o build/test_dsp_fast -lpthread
./build/test_dsp_fast $BENCH_ARG
echo "== Preferences tests (in an empty temporary home)"
g++ -O2 -std=gnu++17 -Iplugin tests/test_prefs.cpp -o build/test_prefs
PREFS_HOME=$(mktemp -d)
env -u XDG_CONFIG_HOME HOME="$PREFS_HOME" ./build/test_prefs
echo "== User presets tests (same empty home)"
g++ -O2 -std=gnu++11 -Iplugin tests/test_user_presets.cpp -o build/test_user_presets
env -u XDG_CONFIG_HOME HOME="$PREFS_HOME" ./build/test_user_presets
rm -r "${PREFS_HOME:?}"

echo "== Windows (MinGW-w64)"
make -j"$JOBS" -C plugin BUILD_DIR_SUFFIX=-win DPF_TARGET_DIR=../bin/windows \
     CC=x86_64-w64-mingw32-gcc-posix CXX=x86_64-w64-mingw32-g++-posix AR=x86_64-w64-mingw32-ar

if [ "$1" != windows ]; then
    echo "== Linux"
    make -j"$JOBS" -C plugin BUILD_DIR_SUFFIX=-linux DPF_TARGET_DIR=../bin/linux
    make -C dpf utils/lv2_ttl_generator >/dev/null
    bash dpf/utils/generate-ttl.sh bin/linux   # LV2 description files (.ttl)
fi

if command -v makensis >/dev/null 2>&1; then
    echo "== Windows installer"
    makensis -V2 installer/padifier.nsi
else
    echo "== Windows installer skipped (makensis not found: apt install nsis)"
fi
ls bin/*
