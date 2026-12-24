#!/bin/bash
# Builds the PyroWave vs HEVC benchmark (pyrowave_bench.swift). Usage: pyrowave_bench.sh <output folder>
set -euo pipefail
AQUI="$(cd "$(dirname "$0")" && pwd)"; OUT="$1"
bash "$AQUI/../pyrowave/compilar.sh" "$OUT"
xcrun swiftc -O -swift-version 5 -import-objc-header "$OUT/pyrowave_metal.h" "$AQUI/pyrowave_bench.swift" -L "$OUT" -lpyrowave-metal -Xlinker -rpath -Xlinker @executable_path -o "$OUT/pyrowave_bench"
