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
if [ -n "${CUERPO:-}" ]; then       # prueba de cuerpo: registrar el saque (0x08A2FEFF)
  EXTRA="${EXTRA}"$'\nPES6_CAM_LOG=1'
fi
if [ -n "${GFX:-}" ]; then
  printf 'gfx=%s\n' "$GFX" > /tmp/settings_gfx.txt
  adb push /tmp/settings_gfx.txt $D/settings.txt >/dev/null
fi
if [ -n "${STADIUM_VIS:-}" ]; then
  EXTRA="${EXTRA}"$'\nPES6_STADIUM_VIS=1'
fi
if [ "${REF_PES5:-}" = "1" ]; then
  printf 'layout=2\nreferee=1\n' > /tmp/settings.txt
  adb push /tmp/settings.txt $D/settings.txt >/dev/null
fi

# --- Fase 5: self-test nativo y partido real en lanzamientos separados ---
# El self-test deja la simulacion detenida tras ejecutarse (sigue renderizando), por
# eso el partido real de telemetria se lanza despues sin PES6_REF_TEST.
if [ "${REF_PES5:-}" = "1" ]; then
  o=out/cam_1.0; mkdir -p "$o"
  TMO=$((WAIT * 2))

  log_text() { adb exec-out cat $D/pes6.log 2>/dev/null || true; }
  app_pid() { adb shell pidof $PKG 2>/dev/null | tr -d '\r'; }
  launch_app() {
    adb shell am force-stop $PKG; adb shell rm -f $D/pes6.log
    adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
  }
  wait_selftest() {
    local waited=0
    sleep 5
    while [ $waited -lt "$TMO" ]; do
      if log_text | grep -Eq '\[refp5test\] done (PASS|FAIL)'; then return 0; fi
      local pid; pid=$(app_pid)
      if [ -z "$pid" ] && [ $waited -ge 15 ]; then
        echo "::error=self-test: proceso terminado"; return 3
      fi
      sleep 5; waited=$((waited+5))
    done
    return 1
  }
  wait_match() {
    local waited=0
    sleep 5
    while [ $waited -lt "$TMO" ]; do
      local line frames resolver bad
      line=$(log_text | grep '\[refp5match\]' | tail -n 1)
      if [ -n "$line" ]; then
        frames=$(printf '%s\n' "$line" | sed -n 's/.*frames=\([0-9][0-9]*\).*/\1/p')
        resolver=$(printf '%s\n' "$line" | sed -n 's/.*resolver=\([0-9][0-9]*\).*/\1/p')
        bad=$(printf '%s\n' "$line" | sed -n 's/.*bad=\([0-9][0-9]*\).*/\1/p')
        if [ -n "$frames" ] && [ -n "$resolver" ] && [ -n "$bad" ] &&
           [ "$frames" -ge 300 ] && [ "$resolver" -ge 1 ] && [ "$bad" = "0" ]; then
          return 0
        fi
      fi
      local pid; pid=$(app_pid)
      if [ -z "$pid" ] && [ $waited -ge 15 ]; then
        echo "::error=partido real: proceso terminado"; return 3
      fi
      if [ $((waited % STEP)) -eq 0 ] && [ $waited -gt 0 ]; then
        adb exec-out screencap -p > "$o/t$(printf %04d $waited).png" || true
      fi
      sleep 5; waited=$((waited+5))
    done
    return 1
  }

  # 1) self-test nativo (PES6_REF_TEST=1).
  printf 'PES6_INPUT=%s\nPES6_CAMERA=1.0\nPES6_FPS_LOG=1\nPES6_REF_TEST=1\n' "$INPUT" > /tmp/env.txt
  adb push /tmp/env.txt $D/env.txt >/dev/null
  launch_app
  st=0; wait_selftest || st=$?
  adb pull $D/pes6.log "$o/pes6_selftest.log" >/dev/null 2>&1 || true
  grep -E '\[gameplay\]|\[refp5test\]' "$o/pes6_selftest.log" || true
  [ "$st" -eq 0 ] || { echo "::error=self-test sin final en timeout"; exit 1; }
  grep -q '\[refp5test\] done PASS' "$o/pes6_selftest.log" || { echo "::error=prueba nativa arbitro PES5 sin PASS"; exit 1; }

  # 2) partido real limpio (sin self-test): telemetria de contacto/decision.
  printf 'PES6_INPUT=%s\nPES6_CAMERA=1.0\nPES6_FPS_LOG=1\nPES6_REF_MATCH_LOG=1\n' "$INPUT" > /tmp/env.txt
  adb push /tmp/env.txt $D/env.txt >/dev/null
  launch_app
  st=0; wait_match || st=$?
  pid=$(app_pid); echo "pid=$pid" > "$o/hilos.txt"
  adb pull $D/pes6.log "$o/pes6.log" >/dev/null 2>&1 || true
  adb logcat -b all -d -t 1500 > "$o/logcat.txt" 2>&1 || true
  grep -E '\[gameplay\]|\[refp5match\]' "$o/pes6.log" || true
  grep '\[refp5match\]' "$o/pes6.log" > "$o/match_summary.txt" 2>/dev/null || true
  [ "$st" -eq 0 ] || { echo "::error=partido real sin telemetria de contacto PES5 en timeout"; exit 1; }
  grep -q '\[gameplay\].*referee PES5' "$o/pes6.log" || { echo "::error=partido real sin referee PES5"; exit 1; }
  grep -Eq '\[refp5match\].*resolver=[1-9].*bad=0' "$o/pes6.log" || { echo "::error=partido real sin telemetria valida PES5"; exit 1; }
  exit 0
fi

for k in $CAMS; do
  o=out/cam_$k; mkdir -p "$o"
  printf 'PES6_INPUT=%s\nPES6_CAMERA=%s\nPES6_FPS_LOG=1%s\n' "$INPUT" "$k" "$EXTRA" > /tmp/env.txt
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
done
