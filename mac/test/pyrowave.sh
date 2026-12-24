#!/bin/bash
# Prueba PyroWave de punta a punta sin visor: un «Quest» de mentira se conecta a NativeLink por una dirección como la del
# cable (fe80::1 de esta misma Mac), recibe los cuadros y los decodifica. En otro puerto: no molesta a un VRmin abierto.
set -e
cd "$(dirname "$0")/.."; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
bash pyrowave/compilar.sh "$T"
{
  sed -n '/^import/p' renderer/main.swift
  echo 'let env = ["VR_CODEC": "pyrowave", "VR_MBPS": "400"]'
  echo 'let W = 3072, H = 1536, EYE = 1536, FPS = 90, BITRATE = 70_000_000, MBPS = 400; var CODEC_HEVC = true'
  echo 'enum FOVEA { static let on = false, text = "0" }; enum QuestModel { static var name = "" }'
  for c in Link PyroWave Encoder Shared Perf; do awk "/^final class $c \{/,/^}\$/" renderer/main.swift; done
  awk '/^struct EyeView/,/^struct Pose/' renderer/main.swift
  awk '/^let NATIVE_PORT/,/^\/\/ MARK: - Mensajes del Quest/' renderer/main.swift | sed 's/= 9100/= 19100/; s/= 9101/= 19101/'
  cat test/pyrowave_main_tail.swift
} > "$T/main.swift"
xcrun swiftc -O -swift-version 5 -import-objc-header "$T/pyrowave_metal.h" "$T/main.swift" -L "$T" -lpyrowave-metal -Xlinker -rpath -Xlinker @executable_path -o "$T/prueba" 2> "$T/err.txt" \
  || { grep -m15 "error:" "$T/err.txt"; exit 1; }
cd "$T"; ./prueba
