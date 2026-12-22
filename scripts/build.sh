#!/usr/bin/env bash
# Builds dist/ps5-retro-trophies.elf and its embedded SceShellUI module (build/shellui_mod.elf).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${PS5_PAYLOAD_SDK:-/sdk}"
if [[ ! -x "$SDK/bin/prospero-clang" && -x "/mnt/c/ps5/ps5-forwarder-manager/.deps/native/ps5-payload-sdk/bin/prospero-clang" ]]; then
  SDK="/mnt/c/ps5/ps5-forwarder-manager/.deps/native/ps5-payload-sdk"
fi
if [[ ! -x "$SDK/bin/prospero-clang" ]]; then
  echo "error: PS5_PAYLOAD_SDK not found (set PS5_PAYLOAD_SDK to ps5-payload-sdk path)" >&2
  exit 1
fi

TP="$ROOT/third_party"
BUILD="$ROOT/build"
OUT="$ROOT/dist/ps5-retro-trophies.elf"

CC="$SDK/bin/prospero-clang"
CXX="$SDK/bin/prospero-clang++"

if [[ "${1:-}" == "--clean" ]]; then
  rm -rf "$BUILD" "$OUT"
fi

mkdir -p "$BUILD/obj_mod" "$BUILD/obj_ldr" "$ROOT/dist"

COMMON_INCS=(
  "-I$ROOT/payload"
  "-I$TP/include"
  "-I$TP/libNineS/include"
  "-I$TP/libonion_detour/include"
  "-I$TP/libonion_elfldr/include"
  "-I$TP/libonion_proc/include"
  "-I$TP/libonion_platform/include"
)

CFLAGS=(-O2 -fPIC -fPIE -march=znver2 -ffunction-sections -fdata-sections -Wall -Wno-unused-function -Wno-unused-parameter)
CXXFLAGS=("${CFLAGS[@]}" -std=c++20 -fno-exceptions -fno-rtti)

echo "==> [ps5-retro-trophies] Building shellui_mod.elf (SceShellUI in-process module)"
MOD_OBJS=()
for src in \
  "$ROOT/shellui/shellui_mod.cpp" \
  "$TP/libonion_detour/source/detour.cpp" \
  "$TP/libonion_detour/source/hde64.cpp" \
  "$TP/libonion_detour/source/hotpatch.cpp" \
  "$TP/libonion_detour/source/trampoline_arena.cpp" \
  "$TP/libonion_detour/source/x64_relocator.cpp" \
  "$TP/libonion_proc/source/proc.cpp" \
  "$TP/libonion_proc/source/proc_dmap.cpp" \
  "$TP/libonion_proc/source/proc_query.cpp" \
  "$TP/libonion_proc/source/ucred.cpp"
do
  obj="$BUILD/obj_mod/$(basename "$src").o"
  "$CXX" "${CXXFLAGS[@]}" "${COMMON_INCS[@]}" -c "$src" -o "$obj"
  MOD_OBJS+=("$obj")
done

"$CC" "${CFLAGS[@]}" "${COMMON_INCS[@]}" -c "$TP/libonion_platform/source/log.c" -o "$BUILD/obj_mod/log.c.o"
MOD_OBJS+=("$BUILD/obj_mod/log.c.o")

"$CXX" -fPIE -Wl,--gc-sections "${MOD_OBJS[@]}" -o "$BUILD/shellui_mod.elf" -lkernel_sys

echo "==> [ps5-retro-trophies] Building ps5-retro-trophies.elf (standalone payload)"
LDR_OBJS=()
for src in \
  "$ROOT/payload/loader_main.cpp" \
  "$ROOT/payload/config.cpp" \
  "$ROOT/payload/exit_sync.cpp" \
  "$ROOT/payload/trophy2.cpp" \
  "$ROOT/payload/ra_client.cpp" \
  "$ROOT/payload/web_server.cpp" \
  "$ROOT/payload/json.cpp" \
  "$TP/libonion_proc/source/proc.cpp" \
  "$TP/libonion_proc/source/proc_dmap.cpp" \
  "$TP/libonion_proc/source/proc_query.cpp" \
  "$TP/libonion_proc/source/ucred.cpp"
do
  obj="$BUILD/obj_ldr/$(basename "$src").o"
  "$CXX" "${CXXFLAGS[@]}" "${COMMON_INCS[@]}" -c "$src" -o "$obj"
  LDR_OBJS+=("$obj")
done

for src in \
  "$ROOT/payload/embedded_mod.c" \
  "$TP/libNineS/src/injector.c" \
  "$TP/libNineS/src/main.c" \
  "$TP/libNineS/src/notify.c" \
  "$TP/libonion_elfldr/source/elfldr.c" \
  "$TP/libonion_elfldr/source/pt.c" \
  "$TP/libonion_platform/source/fs.c" \
  "$TP/libonion_platform/source/log.c"
do
  obj="$BUILD/obj_ldr/$(basename "$src").o"
  "$CC" "${CFLAGS[@]}" -D_POSIX_SOURCE -D_POSIX_C_SOURCE=200112 -D__BSD_VISIBLE=1 -D__XSI_VISIBLE=500 \
    "${COMMON_INCS[@]}" -c "$src" -o "$obj"
  LDR_OBJS+=("$obj")
done

"$CXX" -fPIE -Wl,--gc-sections "${LDR_OBJS[@]}" -o "$OUT" \
  -lkernel_sys -lSceSystemService -lSceNotification -lSceUserService -lSceNet -lSceSsl -lSceHttp2
echo "==> [ps5-retro-trophies] Built $OUT ($(wc -c < "$OUT") bytes)"
