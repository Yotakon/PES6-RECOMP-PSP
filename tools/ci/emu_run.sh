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
# SOLO CI: pantalla y resolucion interna altas para ver la piel
adb shell wm size 1920x960; adb shell wm density 480
printf 'res=3\n' > /tmp/settings_res.txt; adb push /tmp/settings_res.txt $D/settings.txt >/dev/null
adb shell mkdir -p $D/assets/heads
adb push data/head.p6m $D/assets/heads/1475.p6m >/dev/null
rm -rf data/bodies; adb shell rm -rf $D/assets/bodies   # SOLO CI: cuerpos PSP, los P6M salen deformados
for k in $CAMS; do for luz in juego sinluz orig origsl; do
  o=out/cam_${k}_$luz; mkdir -p "$o"
  CI_ENV=""
  case $luz in juego|sinluz) CI_ENV=$'\nPES6_HEAD_ALL=1475';; esac
  case $luz in sinluz|origsl) CI_ENV+=$'\nPES6_HEAD_UNLIT=1';; esac
  printf 'PES6_INPUT=%s\nPES6_CAMERA=%s\nPES6_FPS_LOG=1\nPES6_REF_MATCH_LOG=1%s\n' "$INPUT" "$k" "$EXTRA$CI_ENV" > /tmp/env.txt
  adb push /tmp/env.txt $D/env.txt >/dev/null
  adb shell am force-stop $PKG; adb shell rm -f $D/pes6.log
  adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
  t=0
  while [ $t -lt "$WAIT" ]; do
    sleep "$STEP"; t=$((t+STEP))
    adb exec-out screencap -p > "$o/t$(printf %04d $t).png" || true
  done
  pid=$(adb shell pidof $PKG | tr -d '\r'); echo "pid=$pid" > "$o/hilos.txt"
  [ -n "$pid" ] && adb shell debuggerd -b "$pid" >> "$o/hilos.txt" 2>&1 || true
  adb shell ls /data/tombstones >> "$o/hilos.txt" 2>&1 || true
  adb pull $D/pes6.log "$o/pes6.log" >/dev/null 2>&1 || true
  adb logcat -b all -d -t 1500 > "$o/logcat.txt" 2>&1 || true
  echo "faltas PES6: $(grep -c '\[ref6match\]' "$o/pes6.log")"; grep '\[ref6match\]' "$o/pes6.log" || true
done; done
