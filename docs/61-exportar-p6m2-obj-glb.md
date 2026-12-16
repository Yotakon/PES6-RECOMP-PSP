# 61 — Exportar P6M2 y PS2 VIF a OBJ/GLB para inspeccionar la forma (16/12/2026)

Herramienta nueva `tools/ps2/p6_export.py` para comparar visualmente el estadio P6M2 con el
VIF original de PS2.

## Uso

```bash
# P6M2 (P6PAK) -> GLB o OBJ (slot 8 = modelo principal; --slot all = todos los slots)
python3 tools/ps2/p6_export.py pack assets/stadiums.p6pak salida.glb --stadium 2 --slot 8 --no-sky
python3 tools/ps2/p6_export.py pack assets/stadiums.p6pak salida.obj --stadium 2 --slot 8 --no-sky

# VIF original de PS2 (0_text.afs o ISO) -> GLB/OBJ, mismos slots
python3 tools/ps2/p6_export.py ps2 pes6data/ps2_0_text.afs original.glb --stadium 2 --slot 8 --no-sky
python3 tools/ps2/p6_export.py ps2 pes6data/ps2_0_text.afs original.obj --stadium 2 --slot 8 --no-sky
```

- `.glb`: glTF 2.0 binario con POSITION/NORMAL/TEXCOORD_0, índices u32, primitivas por
  sección/textura, materiales doble cara y texturas P6TX convertidas a PNG embebido.
- `.obj`: Wavefront OBJ con `.mtl` y PNGs junto al archivo; coordenadas tal cual, sin
  transformar.
- `--no-sky` omite las secciones de textura de cielo `0x2718` (modelo 0 del paquete) para
  ver la forma del estadio.
- En `ps2` los modelos del paquete principal se separan como grupos `main_modelNN` y se
  pueden comparar con la malla combinada de P6M2.

## Resultado de prueba (Catalonia Stadium / Nou Camp, estadio 2)

Generado en `assets/p6m_debug/`:

- `p6m2_stadium02_main.glb` y `.obj`: 7 925 vértices en el buffer (7 844 usados por
  triángulos), 4 227 triángulos, 31 grupos de textura, 29 texturas.
- `ps2_original_stadium02_main.glb` y `.obj`: 7 844 vértices usados, 4 227 triángulos,
  68 grupos (por modelo original), 29 texturas.
- Ambos tienen exactamente el mismo conjunto de triángulos por posiciones (4 217 claves
  únicas redondeadas a 0.01; 0 triángulos solo en uno u otro) y el mismo bounding box de
  geometría referenciada: x −6081.25..6081.25, y −3020.75..7.3125, z −4398.625..5434.375.
- El P6M2 del pack de prueba tenía vértices de cielo no referenciados en el buffer al
  omitir sus secciones (de ahí 7 925 vértices totales y bbox z 6400 en crudo); la geometría
  visible coincide con el original. La diferencia de forma en el juego, si persiste, no
  viene de la triangulación del VIF en el paquete probado: habrá que revisar
  transformación/cielo/texturas o el estado de dibujo del GE.

## Inspección con y sin textura y comparación (16/12/2026)

El exportador elimina automáticamente los vértices no referenciados por triángulos
(`prune_scene`) para que el bounding box de los visores sea el de la forma real. Se añadió
`--no-textures` para exportar la misma geometría sin texturas ni materiales. El visor CLI
`p6m` admite `--dist`/`--panx`/`--pany` para encuadrar mejor.

```bash
# con textura y sin textura (GLB/OBJ), P6M2 y VIF PS2
python3 tools/ps2/p6_export.py pack PACK.p6pak p6m2_main.glb --stadium 2 --slot 8 --no-sky
python3 tools/ps2/p6_export.py ps2  AFS        ps2_main.glb  --stadium 2 --slot 8 --no-sky
python3 tools/ps2/p6_export.py pack PACK.p6pak p6m2_notex.glb --stadium 2 --slot 8 --no-sky --no-textures
python3 tools/ps2/p6_export.py ps2  AFS        ps2_notex.glb  --stadium 2 --slot 8 --no-sky --no-textures

# renders con el visor software (640x480, yaw 35, pitch -20, dist 1.05)
p6m render p6m2_main.glb render.png --mode tex --size 640x480 --yaw 35 --pitch -20 --dist 1.05
p6m render ps2_main.glb  render.png --mode solid --size 640x480 --yaw 35 --pitch -20 --dist 1.05
p6m render ps2_notex.glb render.png --mode solid --size 640x480 --yaw 35 --pitch -20 --dist 1.05
```

Resultados (Catalonia Stadium, estadio 2; salidas en `assets/p6m_debug/`, no versionadas):

- **Geometría:** ambos modelos tienen 4 227 triángulos, 7 844 vértices usados y el mismo
  bounding box (`x -6081.25..6081.25`, `y -3020.75..7.3125`, `z -4398.625..5434.375`). El
  conjunto de triángulos por posición (4 217 claves únicas; 10 claves repetidas de forma
  idéntica) coincide, y por triángulo también coinciden la textura asignada, las UV y las
  normales (multiconjuntos idénticos; 0 diferencias). El pack P6M2 conserva 81 vértices no
  referenciados en el buffer, pero ya no afectan al exportado.
- **Sin textura (`--no-textures`):** GLB/OBJ sin imágenes ni materiales (0 texturas). Los
  renders sólidos de P6M2 y del VIF PS2 son idénticos píxel a píxel (0 píxeles distintos).
- **Con textura:** ambos muestran las 29 texturas aplicadas en el mismo sitio (verde del
  campo, gradas, cubierta y vallas). El render texturado difiere en 2 381 de 307 200 píxeles
  (0,78 %, máximo 140 por canal), concentrado en la zona central/superior; en modo sólido
  difieren 99 píxeles (0,03 %) y en wireframe 1 píxel. Como la asignación de textura/UV/normal
  por triángulo es idéntica y sin textura la imagen es exactamente igual, no es una diferencia
  de geometría ni de mapeado: es el orden de dibujo de los grupos (31 grupos fusionados por
  textura en P6M2 frente a 68 grupos por modelo/textura en PS2) sobre superficies coincidentes
  y el tratamiento de alfa en el visor.
- **Todos los slots (`--slot all --no-sky`):** 23 239 triángulos en ambos; P6M2 los agrupa en
  11 slots (0..10) y el original en 23 modelos (`main_modelNN`, 8 `pubNN`, `val09/val10`),
  con 31 texturas. Los triángulos totales también coinciden.

## Herramientas externas aportadas

- `stadium_modifier.py` (Blender 2.67, PES Indie Team): confirma la estructura del modelo PS2
  de estadio (cabecera `0xFF000003`, lista de texturas como IDs de 4 bytes, partes VIF con
  posiciones/normales/UV y tri-strips) y separa los cuatro componentes (estadio, vallas,
  público local/visitante), también con soporte PSP. Su lectura de IDs y partes coincide con
  `p6_import.py`/`p6_export.py`; no se usa en Android.
- `Stadium Textures Exporter_1.0.0.exe` (Windows, ejecutable PyInstaller con PIL): extrae las
  imágenes del archivo principal del estadio. Es redundante con la decodificación de texturas
  ya incluida en `p6_export.py` (`P6TX`/PS2 -> PNG).
