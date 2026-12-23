#!/bin/bash
# Prueba de la captura de graficos (ge_rec.c) con la app en marcha en el emulador. Uso: captura_run.sh <dir salida>
# Pulsa la camara y luego L3+R3, trae PES6Recomp/dumps y reproduce cada volcado en el PC del runner.
# Los ge.p6gd llevan datos del juego: se quedan en /tmp, a la salida solo van imagenes y numeros.
set -u
o=$1; D=/storage/emulated/0/PES6Recomp
adb exec-out screencap -p > /tmp/tam.png
read -r X Y < <(python3 -c "from PIL import Image; w,h=Image.open('/tmp/tam.png').size; print(round(w*0.635), round(h*0.93))")
adb shell input tap "$X" "$Y"; sleep 1; adb exec-out screencap -p > "$o/captura_boton.png"; sleep 9
echo "dumps tras el boton: $(adb shell ls $D/dumps | wc -l)"
adb shell input keycombination -t 1500 106 107; sleep 3
echo "dumps tras L3+R3 1,5 s (debe ser igual): $(adb shell ls $D/dumps | wc -l)"
adb shell input keycombination -t 3600 106 107; sleep 10
echo "dumps tras L3+R3 3,6 s (uno mas): $(adb shell ls $D/dumps | wc -l)"
rm -rf /tmp/dumps; adb pull $D/dumps /tmp/dumps >/dev/null
cmake -S third_party/psprecomp -B /tmp/pr -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-DPSP_MEM_FAST >/dev/null && ninja -C /tmp/pr psprecomp >/dev/null
gcc -O2 -w -DPSP_MEM_FAST -Iruntime/common -Ithird_party/psprecomp/include tools/ge_dump/ge_replay.c runtime/common/png.c \
    "$(find /tmp/pr -name libpsprecomp.a | head -1)" -lz -lm -lpthread -o /tmp/replay_sw
i=0
for d in /tmp/dumps/*/; do
  i=$((i+1))
  ls -l "$d"
  cp "$d/pantalla.png" "$o/pantalla_$i.png"
  if /tmp/replay_sw "$d/ge.p6gd" "/tmp/rep$i.ppm" > /tmp/rep.log 2>&1; then
    python3 -c "from PIL import Image; Image.open('/tmp/rep$i.ppm').save('$o/reproducido_$i.png')"
    grep -E "^(display|ge)" /tmp/rep.log
    # la pantalla puede ser mas ancha (16:9, docs/31): se comparan los 480 del centro
    python3 -c "from PIL import Image; a=Image.open('$o/pantalla_$i.png'); x=(a.width-480)//2; a.crop((x,0,x+480,272)).save('/tmp/centro.png')"
    python3 tools/ge_dump/psnr.py "$o/reproducido_$i.png" /tmp/centro.png
  else
    echo "reproduccion $i FALLO"; tail -20 /tmp/rep.log
  fi
done
