# 64 — GS dump de PES 6 PS2 con jugadores (16/12/2026)

Dump: `Pro Evolution Soccer 6_SLES-54362_20261216152423.gs.zip` (ARMSX2, Retroid Pocket 5,
Turnip, PES 6 PAL `SLES-54362`, partido con Lehmann en portería).

## Qué contiene

- 4 frames de 640x480; 236 grupos de vértices y 32 239 vértices en el frame 0.
- Estado congelado con **4 MB de VRAM** en `state_start + 425` (offset `0x1A9` del
  dump; cabecera v9 de 425 B; `state_size - 4 MB = 509` incluye 84 B de cola). Ahí están
  las texturas, paletas y framebuffer. `vram_snapshot` ya usa 425 en estado v9.
- Los jugadores se dibujan en varios grupos por piezas/materiales. Grupos identificados
  por posición en pantalla y estado:
  - **0x2740** 512x256 PSMT8, CLUT `0x3E14`: kit del portero (`g103`, `g107`; el grupo
    grande tiene 924 vértices en pantalla).
  - **0x2E60** 256x128 PSMT8, CLUT `0x3E14`: kit/cuerpo de jugadores de campo del equipo
    rojo-blanco (`g116`, `g122`, `g128`, `g135`, `g141`, `g147`, `g153`, `g158`, ...).
  - **0x2DC0** 256x128 PSMT8, CLUT `0x3E10`: kit del otro equipo (amarillo/azul; grupos del
    bloque derecho, p. ej. `g167`..`g212`).
  - **0x39C0** 256x128 PSMT8 con CLUT por jugador (`0x3F50`, `0x3F58`, `0x3F5C`, `0x3F60`):
    piel/cuerpo; 39 grupos, 4 624 vértices en total.
  - **0x3A60** 256x128 PSMT8 con CLUT distinto por jugador (`0x3C20`..`0x3DBC`):
    cabeza/cara/pelo; 16 grupos, 4 144 vértices (un grupo de ~200–400 vértices por
    jugador en la zona de la cabeza).
  - **0x2020** 128x64 PSMT8 con CLUT por jugador: botas (grupos junto a los pies).
  - Otras piezas de jugador: `0x2100`/`0x23E0`/`0x23A0`/`0x3AE0`/`0x2000`/`0x21A0`/
    `0x31E0` (guantes, cabeza, botas/portero) según el grupo y la posición.
- Texturas extraídas de VRAM en `build/gs_dump_20261216/tex/` y hoja
  `build/gs_dump_20261216/players_sheet.png` (no versionadas).

## Herramienta

`tools/ps2/gsdump_inspect.py` añade el subcomando `tex`:

```
gsdump_inspect.py tex DUMP.gs.zst --tbp 0x2e60 --out textura.png
```

Toma PSM, tamaño, CLUT y CSM del primer draw que usa ese TBP (se pueden sobrescribir con
`--psm/--width/--height/--cbp/--csm/--csa`), deshace el swizzle PSMT8/PSMT4 y escribe PNG.
La VRAM se localiza como `state_start + state_size - 4 MB`.

## Qué sirve y qué no

- **Sirve:** texturas y paletas reales de jugadores en VRAM, estados GS (filtrado, alpha
  test, mezcla, niebla, z-test), UV/colores y silueta en pantalla; permite contrastar
  texturas, aspect ratio y proporciones del render nativo.
- **No sirve para recuperar el modelo/rig:** los paquetes GS solo traen vértices ya
  transformados a pantalla (`x,y,z`, UV, color, ADC); no hay posiciones de reposo,
  trozos VIF, huesos, pesos ni índices originales. El modelo y skin para el LOD/P6M
  siguen saliendo del VIF de `0_text.afs`; este dump es referencia visual y de texturas.
