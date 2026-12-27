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
INPUT="${GUION:-$PES6_INPUT${EXTRA_INPUT:-}}"   # GUION: PES6_INPUT completo (otros modos)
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
if [ -f data/boots.p6pak ]; then
  adb shell mkdir -p $D/assets >/dev/null 2>&1 || true
  adb push data/boots.p6pak $D/assets/boots.p6pak >/dev/null
else
  adb shell rm -f $D/assets/boots.p6pak >/dev/null 2>&1 || true
fi
if ls data/heads/*.p6m >/dev/null 2>&1; then
  adb shell mkdir -p $D/assets/heads >/dev/null 2>&1 || true
  adb push data/heads/. $D/assets/heads/ >/dev/null
elif ls data/faces/*.p6m >/dev/null 2>&1; then
  adb shell mkdir -p $D/assets/heads >/dev/null 2>&1 || true
  adb push data/faces/. $D/assets/heads/ >/dev/null
fi
if [ -n "${CAPTURA:-}" ]; then     # capturas en alta resolucion (3x: 1440x816 o mas ancha)
  { echo "res=3"; [ -z "${GFX:-}" ] || echo "gfx=$GFX"; } > /tmp/settings_cap.txt
fi
EXTRA=""
if [ -n "${CLIMA:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_WEATHER='"$CLIMA"
fi
adb shell mkdir -p $D/config >/dev/null 2>&1 || true
if [ -n "${GFX:-}" ]; then
  printf 'gfx=%s\n' "$GFX" > /tmp/settings_gfx.txt
  adb push /tmp/settings_gfx.txt $D/config/settings.txt >/dev/null
fi
if [ -n "${CAPTURA:-}" ]; then adb push /tmp/settings_cap.txt $D/config/settings.txt >/dev/null; fi
if [ -n "${STADIUM_VIS:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_STADIUM_VIS=1'
fi
if [ -n "${GUION:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_KIT_LOG=1\nPES6_FACE_LOG=1'
fi
if [ -n "${ENV_EXTRA:-}" ]; then
  EXTRA="${EXTRA}"$'\n'"$(printf %s "$ENV_EXTRA" | tr ' ' '\n')"
fi
if [ -n "${SIN_CUERPOS:-}" ]; then adb shell rm -rf $D/assets/bodies >/dev/null 2>&1 || true; fi
for k in $CAMS; do
  o=out/cam_$k; mkdir -p "$o"
  printf 'PES6_INPUT=%s\nPES6_CAMERA=%s\nPES6_FPS_LOG=1\nPES6_REF_MATCH_LOG=1%s\n' "$INPUT" "$k" "$EXTRA" > /tmp/env.txt
  adb shell mkdir -p $D/config >/dev/null 2>&1 || true
  adb push /tmp/env.txt $D/config/env.txt >/dev/null
  adb shell am force-stop $PKG; adb shell rm -f $D/pes6.log
  adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
  t=0
  while [ $t -lt "$WAIT" ]; do
    sleep "$STEP"; t=$((t+STEP))
    adb exec-out screencap -p > "$o/t$(printf %04d $t).png" || true
    if [ -n "${CAPTURA:-}" ] && [ $t -ge "$CAPTURA" ] && [ ! -f "$o/captura_boton.png" ]; then bash tools/ci/captura_run.sh "$o"; fi
  done
  pid=$(adb shell pidof $PKG | tr -d '\r'); echo "pid=$pid" > "$o/hilos.txt"
  [ -n "$pid" ] && adb shell debuggerd -b "$pid" >> "$o/hilos.txt" 2>&1 || true
  adb shell ls /data/tombstones >> "$o/hilos.txt" 2>&1 || true
  adb pull $D/pes6.log "$o/pes6.log" >/dev/null 2>&1 || true
  adb logcat -b all -d -t 1500 > "$o/logcat.txt" 2>&1 || true
  echo "faltas PES6: $(grep -c '\[ref6match\]' "$o/pes6.log")"; grep '\[ref6match\]' "$o/pes6.log" || true
done
