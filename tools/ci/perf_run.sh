#!/bin/bash
# Perfil de CPU de la app en pleno partido (emulador de CI): hilos (top) y funciones (simpleperf).
# Uso: perf_run.sh <carpeta de salida>. Lo llama emu_run.sh con PES6_CI_PERF=1.
o=$1; PKG=com.pes6port; DUR=60
adb root >/dev/null 2>&1; adb wait-for-device; sleep 3
pid=$(adb shell pidof $PKG | tr -d '\r')
[ -n "$pid" ] || { echo "perf: la app no está corriendo"; exit 1; }
adb shell top -H -b -d 10 -n 4 -p "$pid" > "$o/top_hilos.txt" 2>&1
adb shell simpleperf record -p "$pid" -e cpu-clock -f 1000 --duration $DUR -o /data/local/tmp/perf.data > "$o/perf_record.txt" 2>&1
adb pull /data/local/tmp/perf.data /tmp/perf.data >/dev/null || exit 1
SP=$(ls "${ANDROID_HOME:-/usr/local/lib/android/sdk}"/ndk/*/simpleperf/bin/linux/x86_64/simpleperf | tail -1)
libdir=$(adb shell pm path $PKG | head -1 | tr -d '\r' | sed 's/^package://; s#/base.apk$##')/lib/x86_64
rm -rf /tmp/symfs; mkdir -p "/tmp/symfs$libdir"
cp runtime/android/build/libpes6*.so "/tmp/symfs$libdir/"
for k in comm comm,dso dso,symbol comm,dso,symbol; do
  "$SP" report -i /tmp/perf.data --symfs /tmp/symfs --sort "$k" 2>/dev/null | head -150 > "$o/perf_${k//,/_}.txt"
done
grep -E '\[fps\]|\[hint\]' "$o/pes6.log" > /dev/null 2>&1 || true
head -20 "$o/perf_comm.txt"
