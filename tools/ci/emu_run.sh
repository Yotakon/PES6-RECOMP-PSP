#!/bin/bash
# Corre dentro del emulador Android (x86_64): por cada factor de camara, lanza la app con un
# PES6_INPUT que llega a un partido y guarda capturas + pes6.log en out/<factor>/.
# Uso: emu_run.sh "<factores>" <segundos de espera> <intervalo de captura>
set -u
CAMS=${1:-1.3}; WAIT=${2:-420}; STEP=${3:-30}
PKG=com.pes6port; D=/sdcard/PES6Recomp; D2=/sdcard/Android/data/$PKG/files
cd "$(dirname "$0")/../.."
sed '$d' tools/club_match.sh > /tmp/cm.sh
ROOT=$PWD; source /tmp/cm.sh
INPUT=$PES6_INPUT
adb shell appops set $PKG MANAGE_EXTERNAL_STORAGE allow; adb shell pm grant $PKG android.permission.READ_EXTERNAL_STORAGE 2>/dev/null; adb shell pm grant $PKG android.permission.WRITE_EXTERNAL_STORAGE 2>/dev/null
adb shell mkdir -p $D $D2
adb push data/pes6.iso $D/pes6.iso >/dev/null
adb shell cp $D/pes6.iso $D2/pes6.iso
for k in $CAMS; do
  o=out/cam_$k; mkdir -p "$o"
  printf 'PES6_INPUT=%s\nPES6_CAMERA=%s\nPES6_FPS_LOG=1\n' "$INPUT" "$k" > /tmp/env.txt
  adb push /tmp/env.txt $D/env.txt >/dev/null; adb push /tmp/env.txt $D2/env.txt >/dev/null
  adb shell am force-stop $PKG; adb shell rm -f $D/pes6.log $D2/pes6.log
  adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
  t=0
  while [ $t -lt "$WAIT" ]; do
    sleep "$STEP"; t=$((t+STEP))
    adb exec-out screencap -p > "$o/t$(printf %04d $t).png" || true
  done
  adb pull $D/pes6.log "$o/pes6.log" >/dev/null 2>&1 || adb pull $D2/pes6.log "$o/pes6.log" >/dev/null 2>&1 || true
  adb shell "ls -la $D $D2" > "$o/ls.txt" 2>&1
  adb logcat -d -t 300 > "$o/logcat.txt" 2>&1 || true
done
