#!/bin/bash
# Baja PyroWave (la misma versión que usa la Mac, ver mac/pyrowave) y compila su biblioteca para el Quest en
# pyrowave/salida. Es opcional: si está, la app la incluye; si no, la app se compila igual y usa solo HEVC y H.264.
#   ANDROID_HOME=<sdk> bash compilar.sh      (con el NDK y el CMake que usa Gradle)
set -e
cd "$(dirname "$0")"
COMMIT=a32b05e03d70826b19d4d11ff74fe166ed74371b
NDK="${ANDROID_NDK_HOME:-$ANDROID_HOME/ndk/26.1.10909125}"; CMAKE="$ANDROID_HOME/cmake/3.22.1/bin"
baja() {   # carpeta, repositorio, commit
  [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" = "$3" ] && return
  mkdir -p "$1"; git init -q "$1"; git -C "$1" fetch -q --depth 1 "https://github.com/$2" "$3"; git -C "$1" checkout -q --detach FETCH_HEAD
}
F=build/pyrowave
baja $F Themaister/pyrowave.git $COMMIT
baja $F/Granite Themaister/Granite.git "$(sed -n 's/^GRANITE_COMMIT=//p' $F/checkout_granite.sh)"
for m in volk:zeux/volk khronos/vulkan-headers:KhronosGroup/Vulkan-Headers; do
  baja "$F/Granite/third_party/${m%%:*}" "${m#*:}.git" "$(git -C $F/Granite rev-parse "HEAD:third_party/${m%%:*}")"
done
"$CMAKE/cmake" -S $F -B build/android -G Ninja -DCMAKE_MAKE_PROGRAM="$CMAKE/ninja" -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=29 > build/cmake.log
"$CMAKE/ninja" -C build/android pyrowave-shared > build/ninja.log || { tail -30 build/ninja.log; exit 1; }
mkdir -p salida/jni/arm64-v8a; cp build/android/libpyrowave-shared.so salida/jni/arm64-v8a/; cp $F/pyrowave.h salida/
cp -R $F/Granite/third_party/khronos/vulkan-headers/include/. salida/   # (las del NDK son más viejas que las que pide pyrowave.h)
echo "Listo: $(pwd)/salida"
