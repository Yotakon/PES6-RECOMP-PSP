#!/bin/bash
# Corre dentro del emulador Android (x86_64): por cada factor de camara, lanza la app con un
# PES6_INPUT que llega a un partido y guarda capturas + pes6.log en out/<factor>/.
# Uso: emu_run.sh "<factores>" <segundos de espera> <intervalo de captura>
set -u
CAMS=${1:-1.3}; WAIT=${2:-420}; STEP=${3:-30}
PKG=com.pes6port; D=/storage/emulated/0/PES6Recomp   # la raiz de la app con permiso de almacenamiento (pick_root)
cd "$(dirname "$0")/../.."
sed '$d' tools/club_match.sh > /tmp/cm.sh
ROOT=$PWD; source /tmp/cm.sh
INPUT="$PES6_INPUT${EXTRA_INPUT:-}"
case "${EXTRA_INPUT:-}" in FULL:*) INPUT="${EXTRA_INPUT#FULL:}";; esac   # guion propio (sin el de partido)
adb shell appops set $PKG MANAGE_EXTERNAL_STORAGE allow >/dev/null 2>&1 || true
adb shell mkdir -p $D
adb push data/pes6.iso $D/pes6.iso >/dev/null
adb push build/EBOOT.elf $D/EBOOT.elf >/dev/null       # el juego recompilado (sin el APK "bundle")
if [ -f data/logos.p6pak ]; then
  adb shell mkdir -p $D/assets >/dev/null 2>&1 || true
  adb push data/logos.p6pak $D/assets/logos.p6pak >/dev/null
else
  adb shell rm -f $D/assets/logos.p6pak >/dev/null 2>&1 || true
fi
if [ -f data/stadiums.p6pak ]; then
  adb shell rm -rf $D/assets/stadiums $D/assets/stadiums.p6pak >/dev/null 2>&1 || true
  adb shell mkdir -p $D/assets $D/mods/stadiums
  adb push data/stadiums.p6pak $D/assets/stadiums.p6pak >/dev/null
  printf 'PS2 02 Catalonia Stadium\n' > /tmp/last.txt
  adb push /tmp/last.txt $D/mods/stadiums/last.txt >/dev/null
elif [ -d data/stadiums_p6m ] && ls data/stadiums_p6m/*.p6m >/dev/null 2>&1; then
  adb shell rm -rf $D/assets/stadiums $D/assets/stadiums.p6pak >/dev/null 2>&1 || true
  adb shell mkdir -p $D/assets/stadiums $D/mods/stadiums
  adb push data/stadiums_p6m/. $D/assets/stadiums/ >/dev/null
  printf 'PS2 02 Catalonia Stadium\n' > /tmp/last.txt
  adb push /tmp/last.txt $D/mods/stadiums/last.txt >/dev/null
fi
if [ -d data/bodies ] && ls data/bodies/*.p6m >/dev/null 2>&1; then
  adb shell rm -rf $D/assets/bodies >/dev/null 2>&1 || true
  adb shell mkdir -p $D/assets/bodies >/dev/null 2>&1 || true
  adb push data/bodies/. $D/assets/bodies/ >/dev/null
fi
[ -f data/inner.txt ] && adb push data/inner.txt $D/inner.txt >/dev/null
if [ -f data/kits.p6pak ]; then
  adb shell mkdir -p $D/assets >/dev/null 2>&1 || true
  adb push data/kits.p6pak $D/assets/kits.p6pak >/dev/null
else
  adb shell rm -f $D/assets/kits.p6pak >/dev/null 2>&1 || true
fi
EXTRA=""
if [ -n "${CLIMA:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_WEATHER='"$CLIMA"
fi
if [ -n "${GFX:-}" ]; then
  printf 'gfx=%s\n' "$GFX" > /tmp/settings_gfx.txt
  adb push /tmp/settings_gfx.txt $D/settings.txt >/dev/null
fi
if [ -n "${STADIUM_VIS:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_STADIUM_VIS=1'
fi
adb shell wm size 1280x2560; adb shell wm density 640   # capturas 2560x1280
for k in $CAMS; do
  o=out/cam_$k; mkdir -p "$o"
  printf 'PES6_INPUT=%s\nPES6_CAMERA=%s\nPES6_FPS_LOG=1\nPES6_REF_MATCH_LOG=1%s\n' "$INPUT" "$k" "$EXTRA" > /tmp/env.txt
  adb push /tmp/env.txt $D/env.txt >/dev/null
  adb shell am force-stop $PKG; adb shell rm -f $D/pes6.log
  adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
  t=0
  while [ $t -lt "$WAIT" ]; do
    sleep "$STEP"; t=$((t+STEP))
    adb exec-out screencap -p > "$o/t$(printf %04d $t).png" || true
    # toques del cajon (solo esta rama temporal): abrir, flecha derecha, y cerrar
    tap=""; case $t in 450) tap="1280 1244";; 495) tap="1704 1220";; 570) tap="1280 1120";; esac
    if [ -n "$tap" ]; then
      adb shell input tap $tap; sleep 3; adb exec-out screencap -p > "$o/tap$t.png" || true
    fi
  done
  pid=$(adb shell pidof $PKG | tr -d '\r'); echo "pid=$pid" > "$o/hilos.txt"
  [ -n "$pid" ] && adb shell debuggerd -b "$pid" >> "$o/hilos.txt" 2>&1 || true
  adb shell ls /data/tombstones >> "$o/hilos.txt" 2>&1 || true
  adb pull $D/pes6.log "$o/pes6.log" >/dev/null 2>&1 || true
  adb pull $D/inner.txt "$o/inner.txt" >/dev/null 2>&1 || true
  adb logcat -b all -d -t 1500 > "$o/logcat.txt" 2>&1 || true
  echo "faltas PES6: $(grep -c '\[ref6match\]' "$o/pes6.log")"; grep '\[ref6match\]' "$o/pes6.log" || true
done
