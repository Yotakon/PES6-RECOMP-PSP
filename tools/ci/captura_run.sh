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
sudo apt-get install -y -qq glslc libvulkan-dev mesa-vulkan-drivers >/dev/null
for f in ge.vert ge.frag ov.vert ov.frag cloth.comp; do glslc -O runtime/common/shaders/$f -o /tmp/$f.spv; done
python3 tools/spv2c.py /tmp/ge.vert.spv /tmp/ge.frag.spv /tmp/ov.vert.spv /tmp/ov.frag.spv /tmp/cloth.comp.spv /tmp/ge_vk_spv.h
cmake -S third_party/psprecomp -B /tmp/pr -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS=-DPSP_MEM_FAST >/dev/null && ninja -C /tmp/pr psprecomp >/dev/null
# La reproduccion va por Vulkan (lavapipe), como el equipo: misma resolucion interna y mismo ancho.
gcc -O2 -w -DPSP_MEM_FAST -DPES6_HAVE_GL -DPES6_USE_VK -DPES6_VK_HEADLESS -I/tmp -Iruntime/common -Ithird_party/psprecomp/include tools/ge_dump/ge_replay.c runtime/common/png.c \
    "$(find /tmp/pr -name libpsprecomp.a | head -1)" -ldl -lz -lm -lpthread -o /tmp/replay_vk
i=0
for d in /tmp/dumps/*/; do
  i=$((i+1))
  ls -l "$d"
  cp "$d/pantalla.png" "$o/pantalla_$i.png"
  if /tmp/replay_vk "$d/ge.p6gd" "/tmp/rep$i.ppm" > /tmp/rep.log 2>&1; then
    grep -E "^(display|ge:)|captura" /tmp/rep.log
    python3 - "/tmp/rep$i.ppm" "$o/pantalla_$i.png" "$o/reproducido_$i.png" <<'PY'
import math, sys
from PIL import Image, ImageChops
a = Image.open(sys.argv[1]).convert("RGB"); b = Image.open(sys.argv[2]).convert("RGB"); a.save(sys.argv[3])
if a.size != b.size:
    print("tamanos distintos:", a.size, b.size)
else:
    d = ImageChops.difference(a, b)
    mse = sum(v * v * n for band in d.split() for v, n in enumerate(band.histogram())) / (3.0 * a.width * a.height)
    igual = sum(1 for p in d.get_flattened_data() if p == (0, 0, 0)) if hasattr(d, "get_flattened_data") else sum(1 for p in d.getdata() if p == (0, 0, 0))
    print("%dx%d: %.1f dB, %.2f %% de pixeles identicos" % (a.width, a.height, 99 if mse == 0 else 10 * math.log10(65025 / mse), 100.0 * igual / (a.width * a.height)))
PY
  else
    echo "reproduccion $i FALLO"; grep -v "^ge " /tmp/rep.log | tail -20
  fi
done
