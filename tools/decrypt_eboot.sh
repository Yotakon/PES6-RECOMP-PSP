#!/usr/bin/env bash
# PES6PORT — build and run tools/decrypt_eboot.c: a PSP ISO's EBOOT.BIN to a plain ELF.
#
#   bash tools/decrypt_eboot.sh "PES 2010.iso" build/EBOOT_2010.elf
#
# Uses the port's own decryption path (runtime/common/iso_eboot.c + third_party/pspdecrypt),
# so a build that boots is also a build this tool can decrypt. Needs clang and libstdc++.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ $# -ne 2 ]; then
    sed -n '2,7p' "$0" | sed 's/^# \{0,1\}//'
    exit 2
fi
BIN=${TMPDIR:-/tmp}/decrypt_eboot
clang -O2 -o "$BIN" "$ROOT/tools/decrypt_eboot.c" \
    "$ROOT/runtime/common/iso_eboot.c" \
    "$ROOT/third_party/pspdecrypt/pspdecrypt_shim.cpp" \
    "$ROOT/third_party/pspdecrypt/PrxDecrypter.cpp" \
    "$ROOT"/third_party/pspdecrypt/libkirk/*.c \
    -I "$ROOT/third_party/pspdecrypt" -I "$ROOT/third_party/pspdecrypt/libkirk" \
    -I "$ROOT/runtime/common" -lstdc++ -lm
exec "$BIN" "$1" "$2"
