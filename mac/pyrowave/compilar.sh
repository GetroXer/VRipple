#!/bin/bash
# Baja PyroWave (siempre la misma versión: el commit la identifica) y compila su biblioteca para la Mac.
#   bash compilar.sh <carpeta de salida>     deja ahí libpyrowave-metal.dylib y pyrowave_metal.h
set -e
COMMIT=a32b05e03d70826b19d4d11ff74fe166ed74371b
SALIDA="$1"; F="$HOME/Library/Caches/VRmin/pyrowave-$COMMIT"
if [ "$(git -C "$F" rev-parse HEAD 2>/dev/null)" != "$COMMIT" ]; then
  echo "   Bajando PyroWave (una sola vez)..."
  mkdir -p "$F"; git init -q "$F"
  git -C "$F" fetch -q --depth 1 https://github.com/Themaister/pyrowave.git "$COMMIT"
  git -C "$F" checkout -q --detach FETCH_HEAD
fi
M="$F/metal"; mkdir -p "$SALIDA"
xcrun clang++ -arch arm64 -mmacosx-version-min=14.2 -std=c++14 -O2 -fobjc-arc -fvisibility=hidden -DPYROWAVE_EXPORT_SYMBOLS \
  -dynamiclib -install_name @rpath/libpyrowave-metal.dylib "$M"/pyrowave_{common,decoder,encoder}.mm "$M/pyrowave_bitstream.cpp" \
  -framework Foundation -framework Metal -framework IOSurface -o "$SALIDA/libpyrowave-metal.dylib"
cp "$M/pyrowave_metal.h" "$SALIDA/"
