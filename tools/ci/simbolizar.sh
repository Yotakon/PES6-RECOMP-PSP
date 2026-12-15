#!/usr/bin/env bash
# Traduce las direcciones "libpes6_*.so offset 0x..." de un pes6.log (vigilante/crash) a funcion y linea,
# con la libreria SIN recortar de runtime/android/build. Uso: simbolizar.sh pes6.log salida.txt
set -u
LOG=$1; OUT=$2; B=runtime/android/build
A2L=$(ls "${ANDROID_NDK_HOME:-/nonexistent}"/toolchains/llvm/prebuilt/*/bin/llvm-addr2line 2>/dev/null | head -1 || true)
[ -n "$A2L" ] || A2L=$(command -v llvm-addr2line || command -v addr2line)
: > "$OUT"
while IFS= read -r l; do
  if [[ $l =~ (libpes6_(gl|vk)\.so)\ offset\ (0x[0-9a-f]+) ]]; then
    lib=${BASH_REMATCH[1]}; off=${BASH_REMATCH[3]}
    s=$("$A2L" -f -C -i -e "$B/$lib" "$off" 2>/dev/null | paste -sd' ' | cut -c1-240)
    echo "$l  =>  $s" >> "$OUT"
  else echo "$l" >> "$OUT"; fi
done < <(grep -E "^\[vigilante\]|^\[crash\]|^  #|^\[ps2body\] bloque" "$LOG")
