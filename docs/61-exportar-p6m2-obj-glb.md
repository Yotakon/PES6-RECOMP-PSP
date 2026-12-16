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
