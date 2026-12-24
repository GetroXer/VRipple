#!/bin/bash
# Baja PyroWave (la misma versión que usan la Mac y el Quest) y compila su biblioteca para Linux en linux/pyrowave/salida.
# Es opcional para ../host/build.sh: sin ella, VRipple Host se compila igual y usa solo HEVC y H.264.
# (hace falta git, cmake 3.20 o más nuevo y g++)
set -e
cd "$(dirname "$0")"
COMMIT=$(sed -n 's/^COMMIT=//p' ../../quest-app/pyrowave/compilar.sh)
[ "$(cat salida/COMMIT 2>/dev/null)" = "$COMMIT" ] && exit 0
baja() {   # carpeta, repositorio, commit
  [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" = "$3" ] && return
  mkdir -p "$1"; git init -q "$1"; git -C "$1" fetch -q --depth 1 "https://github.com/$2" "$3"; git -C "$1" checkout -q --detach FETCH_HEAD
}
F=build/pyrowave; G=$F/Granite
baja $F Themaister/pyrowave.git "$COMMIT"
baja $G Themaister/Granite.git "$(sed -n 's/^GRANITE_COMMIT=//p' $F/checkout_granite.sh)"
for m in volk:zeux/volk khronos/vulkan-headers:KhronosGroup/Vulkan-Headers; do
  baja "$G/third_party/${m%%:*}" "${m#*:}.git" "$(git -C $G rev-parse "HEAD:third_party/${m%%:*}")"
done
cmake -S $F -B build/linux -DCMAKE_BUILD_TYPE=Release > build/cmake.log
cmake --build build/linux --target pyrowave-shared -j"$(nproc)" > build/make.log 2>&1 || { tail -30 build/make.log; exit 1; }
rm -rf salida; mkdir salida
cp -L build/linux/libpyrowave-shared.so.1 salida/; strip salida/libpyrowave-shared.so.1
cp $F/pyrowave.h salida/; cp -R $G/third_party/khronos/vulkan-headers/include/. salida/
{ cat $F/LICENSE; printf '\n\n---- Granite (https://github.com/Themaister/Granite) ----\n\n'; cat $G/LICENSE; } > salida/LICENSE-PyroWave.txt
echo "$COMMIT" > salida/COMMIT
echo "Listo: $(pwd)/salida"
