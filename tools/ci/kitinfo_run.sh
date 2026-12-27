#!/bin/bash
# La prueba de KITINFO en el emulador (docs/45): un partido por variante, con el mismo guion y las
# mismas capturas, cambiando solo lo que el modulo de kits escribe en la base de equipos.
#
#   tools/ci/kitinfo_run.sh ["control modelo ubic-a ubic-b"] <segundos hasta el final>
#
# El mod de prueba (Arsenal 64 y London FC 69) se genera como kits.p6pak y se envia a
# $D/assets/kits.p6pak; el runtime solo lee assets P6PAK (sin PNG sueltos). El mod de version
# (version.txt) va dentro del APK (PATCHES=kitinfo, ver .github/workflows/emulador.yml); aqui se
# arranca con PES6_VERSION=kitinfo y PES6_INPUT del guion de partido. Las variantes cambian
# PES6_KIT_INFO, capturan cada PASO segundos y guardan pes6.log. Resultado en out/kit/<variante>.
set -u
VARIANTS=${1:-"control modelo ubic-a ubic-b"}
WAIT=${2:-200}
STEP=${3:-20}
PKG=com.pes6port; D=/storage/emulated/0/PES6Recomp   # la raiz de la app con permiso de almacenamiento (pick_root)
cd "$(dirname "$0")/../.."
ROOT=$PWD

# el guion de entrada de un partido de clubes (tools/club_match.sh sin su ultima linea, el exec)
TMP=${TMPDIR:-/tmp}
sed '$d' tools/club_match.sh > "$TMP/cm.sh"
export HOME_SLOT=0 AWAY_SLOT=5
source "$TMP/cm.sh"
INPUT=$PES6_INPUT

adb shell appops set com.pes6port MANAGE_EXTERNAL_STORAGE allow >/dev/null 2>&1 || true
adb shell mkdir -p "$D"
adb push data/pes6.iso "$D/pes6.iso" >/dev/null
adb push build/EBOOT.elf "$D/EBOOT.elf" >/dev/null     # el juego recompilado (sin el APK "bundle")

kitinfo_env() {   # la variante -> PES6_KIT_INFO (el mismo lenguaje que config.txt)
    case "$1" in
        control) echo "" ;;
        modelo)  echo "model=33;collar=0" ;;
        radar)   echo "radar.color=FF00FF" ;;   # los puntos del minimapa: si salen magenta, el KITINFO se aplica
        ubic-a)  echo "name.location=top;logo.location=top;shirt.number.location=center;shorts.number.location=left" ;;
        ubic-b)  echo "name.location=bottom;logo.location=bottom;shirt.number.location=topright;shorts.number.location=both" ;;
        ubic-off) echo "name.location=off;logo.location=off;shirt.number.location=off;shorts.number.location=off" ;;
        *)       echo "" ;;
    esac
}

for v in $VARIANTS; do
    o=out/kit/$v; mkdir -p "$o"
    KITINFO=$(kitinfo_env "$v")
    rm -rf "$TMP/kitmod"
    python3 tools/ci/kitinfo_mod.py "$TMP/kitmod" "$v" || exit 1
    adb shell rm -rf "$D/mods/kitinfo"
    adb push "$TMP/kitmod" "$D/mods/kitinfo" >/dev/null || exit 1
    adb shell mkdir -p "$D/assets"
    adb push "$TMP/kitmod/kits.p6pak" "$D/assets/kits.p6pak" >/dev/null || exit 1
    printf 'PES6_INPUT=%s\nPES6_VERSION=kitinfo\nPES6_KIT_LOG=1\nPES6_FPS_LOG=1\nPES6_KIT_INFO=%s\n' "$INPUT" "$KITINFO" > "$TMP/env.txt"
    adb shell mkdir -p "$D/config" >/dev/null 2>&1 || true
    adb push "$TMP/env.txt" "$D/config/env.txt" >/dev/null || exit 1
    adb shell am force-stop $PKG
    adb shell rm -f "$D/pes6.log"
    adb logcat -c || true
    adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
    t=0
    while [ $t -lt "$WAIT" ]; do
        sleep "$STEP"; t=$((t + STEP))
        adb exec-out screencap -p > "$o/t$(printf %04d $t).png" || true
    done
    adb pull "$D/pes6.log" "$o/pes6.log" >/dev/null 2>&1 || true
    if ! grep -q "read entry" "$o/pes6.log" 2>/dev/null; then
        echo "$v: no llego al partido, segundo intento"
        adb shell am force-stop $PKG; adb shell rm -f "$D/pes6.log"
        adb shell monkey -p $PKG -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1
        t=0
        while [ $t -lt "$WAIT" ]; do
            sleep "$STEP"; t=$((t + STEP))
            adb exec-out screencap -p > "$o/r$(printf %04d $t).png" || true
        done
        adb pull "$D/pes6.log" "$o/pes6.log" >/dev/null 2>&1 || true
    fi
    adb logcat -d -t 400 > "$o/logcat.txt" 2>&1 || true
    adb shell am force-stop $PKG
    echo "$v: $o"
done

# lo que el modulo escribio, para leerlo de un vistazo
for v in $VARIANTS; do
    f=out/kit/$v/pes6.log
    [ -f "$f" ] || continue
    {
        echo "== $v"
        grep -E "^\[kits\]" "$f" | head -40
        echo "-- imagenes"
        grep -E "^\[png\].*(cannot|unsupported|bad)" "$f" | head -10
    } > "out/kit/$v/kitinfo.txt"
done
