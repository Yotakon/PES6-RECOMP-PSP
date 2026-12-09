# 44 — Estudio: modelos glTF nativos

Rama `estudio-gltf`. Solo estudio, sin cambios de código. 2026-12-09.

## 1. Punto de partida (medido en el código)

El fork ya tiene lo caro, a diferencia de un GE solo 2D:

| Pieza | Dónde | Estado |
|---|---|---|
| Matrices world/view/proj/tgen y 8 huesos 4x3 | `ge.c` §1 (`S.world`, `S.view`, `S.proj`, `S.bone[8*12]`) | sí |
| Decodificación de vértice (pos, uv, color, pesos) y skinning | `ge.c` §6 `vformat_decode`, `vertex_transform` | sí (hasta 8 pesos) |
| Depth, culling, blend, alpha test | `ge.c` §4-5; backends `ge_gl.c`, `ge_vk.c` | sí |
| Reemplazo de texturas por hash de texels | `ge.c` §3b (`tr_*`, `mods/<mod>/textures/<hash>.pam`) | sí |
| Gancho por instancia de modelo | `pes6_hooks.h`: `model_render` (`0x08816418`; r4=modelo, r5=instancia, r6=matriz del nodo) | sí, lo usa `faces.c` |
| Volcados de mallas | `PES6_GE_UVDUMP=<f>,all`, `PES6_GE_DLLOG`, `PES6_TEX_DUMP` | sí |
| GE en hilo propio | `ge.c` §6b (`pes6_ge_post`, `pes6_ge_call`) | sí |

Faltan: luces y normales (`ge.c` cabecera: «lighting, fog, morphing... not implemented»), morph, y cualquier lector de glTF o catálogo de mallas.

`docs/28` §5 ya anotó el límite actual: de un parche de PC solo se aprovechan texturas; las mallas de cabeza y pelo quedaron fuera.

## 2. Idea central: alimentar al GE, no a los backends

El camino GE → backend recibe triángulos ya transformados. Para glTF no hace falta un renderer nuevo: basta **sustituir lo que lee `draw_prim`** (`ge.c`, `case C_PRIM`).

1. El host carga un `.glb` y construye en memoria del host un **vertex buffer sintético en formato PSP** (pos float, uv float, color 8888, pesos u8/f32 + índices u16) y su `vtype`.
2. Al llegar un PRIM identificado, `draw_prim` usa ese buffer en lugar de VADDR/IADDR/VTYPE/cuenta del juego, y sigue por `vformat_decode` → `vertex_transform` → backend sin más cambios.
3. Se heredan gratis matrices del juego, huesos, depth, escala ancha, GL y Vulkan, y el hilo GE.

Es «nativo» en el sentido pedido: el `.glb` se lee en el host y no se convierte al formato de modelo de PES 6.

## 3. Identificar la malla a reemplazar

Clave candidata, con datos que el GE ya calcula: `(hash de la textura, vtype, nº de vértices, hash de los primeros N bytes del buffer)`. `PES6_GE_UVDUMP=f,all` ya vuelca una línea por (textura, buffer, vtype) con nombre, dirección y tamaño: es el catálogo de claves.

Dos niveles de contexto, ambos disponibles:
- `model_render` da qué instancia se dibuja (como `faces.c`: personaje → ficha → id de jugador). Sirve para «la cabeza de este jugador».
- La textura sola sirve para objetos únicos (balón, porterías, botas).

Catálogo propuesto: `mods/<mod>/models/<clave>.glb` más un `model.json` opcional (mapa de huesos, escala, rotación, alineación con la malla original).

## 4. Qué hay que resolver (por dificultad)

| Caso | Dificultad | Motivo |
|---|---|---|
| Rígido sin huesos (balón, poste) | baja | un solo draw, matriz del nodo; vtype sin pesos |
| Rígido con textura propia | baja | texturas por `.pam`; glTF trae PNG/JPEG: convertir a `.pam` en la carga |
| Cabeza/pelo de jugador | media | cuelgan de un hueso; hace falta matriz del hueso y escala (`pes6_ge_model_scale`) |
| Cuerpo animado | alta | el GE de PSP solo admite 8 huesos por draw: hay que partir la malla en tandas de ≤8 y remapear `JOINTS_0` a la paleta del original (mapa nombre glTF → hueso del juego) |
| Luces y normales | media | el GE no implementa luces; el juego tampoco las usa de forma visible en jugadores (verificar con `C_LIGHTING` en un volcado) |

## 5. Plan por fases

- **F0 (medida):** volcar con `PES6_GE_UVDUMP=…,all` un partido y listar balón, cabeza y botas: vtype, nº de vértices, huesos. Comprobar con un volcado de listas si el juego usa `C_LIGHTING` y normales.
- **F1 (lector):** `runtime/common/gltf.c` con cgltf (MIT, un solo `.h`): posiciones, UV0, COLOR_0, JOINTS_0/WEIGHTS_0, índices, textura base color. Genera el vertex buffer sintético. Prueba unitaria sin juego (`tools/`).
- **F2 (balón):** catálogo + sustitución en `draw_prim` para un objeto rígido. Aceptación: cuadro de referencia con balón glTF, regresión (`tools/regress.sh`) sin cambios cuando no hay mods.
- **F3 (esqueleto):** partición en tandas de 8 huesos y mapa de huesos por `model.json`; cabeza de un jugador con `model_render`.
- **F4 (herramientas):** `tools/glb_check.py` que valida un `.glb` contra los límites del juego (huesos, vértices, tamaño de textura) y empaqueta un parche (`docs/38`, `mod.json`).

## 6. Riesgos

- Estabilidad de la clave: LOD y buffers reciclados; mitigar con hash de contenido y no de dirección.
- Rendimiento: una malla HD multiplica vértices; el GE en CPU transforma todo (el hilo GE ya estaba al ~40 %): límite de triángulos por objeto y simplificación al cargar.
- Escala/orientación: glTF en metros, +Y arriba; PSP en unidades del juego. Se resuelve con `model.json`.
- Rollback/online (`docs/27`): el renderizado no entra en la foto, pero los catálogos deben ser idénticos en ambas consolas.
- Licencias: solo modelos propios o libres; ningún asset de Konami en el repo (`docs/38`).

## 7. Decisión pendiente

F0 no cambia comportamiento y es lo más barato. F2 con el balón valida la idea completa.

## 8. Estructura de carpetas (basada en la documentación de Kitserver 6, sin `GDB/`)

Fuente: manual de Kitserver 6 (`kitserver6/docs/manual.html`, kitserver.mapote.com/ks6). Se conserva su organización y sus nombres reservados; las carpetas van directamente dentro del parche `<mods>/<id>/`, sin `GDB/`. Imágenes siempre PNG con alfa (se elimina `.pam`, §8.2).

```
<mods>/<id>/
  mod.json   save/   afs/   commentary/            (como hoy)
  kits/map.txt                                     <id equipo>,"<carpeta>"   (comillas obligatorias)
  kits/<carpeta>/<equipo>/
      pa/ pb/  ga/ gb/                             1.ª y 2.ª de jugador y de portero (los guantes del portero van aquí)
      p<extra>/ g<extra>/                          kits extra (px-azul, gc...): cualquier nombre que empiece por p o g
      <kit>/all.png  font.png  shirt.png shorts.png socks.png  config.txt
  kits/masks/   kits/overlay/                      máscaras (PNG de 8 bits) y overlays con alfa
  balls/map.txt                                    "<nombre>","<modelo>","<textura>"   (modelo relativo a balls/mdl/)
  balls/home_map.txt                               <id equipo>,"<nombre de balón>"
  balls/mdl/<modelo>.glb   balls/<textura>.png
  stadiums/map.txt                                 opcional: <id equipo>,"<carpeta>"
  stadiums/<estadio>/info.txt  preview.png  <escenario>/...
  faces/map.txt   hair/map.txt                     <id jugador>,"<archivo>"   (hair: tercer valor, opacidad 0-255)
  boots/map.txt                                    <id jugador>,"<archivo>"
  gloves/map.txt                                   OPCIONAL, no se crea por defecto: <id jugador>, <guante izq>, <guante der>
  skins/map.txt                                    <id jugador>, <skin>, <overlay de guantes opcional>
  textures/<16 hex>.png                            OPCIONAL, no se crea por defecto (reemplazo por hash)
```

### 8.1 Reglas y decisiones

- **Kits:** igual que KS6: `all.*` es la textura completa; `shirt/shorts/socks` la sustituyen por partes y, si faltan, cae a `all`. `config.txt` usa `atributo = valor` (`model`, `collar`, `numbers`, `shirt.number.location`, `name.location`, `radar.color`, `mask`, `overlay`, `shirt.folder`...). Carpetas sin espacios.
- **Guantes:** el kit del portero (`ga`/`gb`) lleva sus guantes por defecto. `gloves/` (como el Gloveserver de KS6) es opcional: no se crea por defecto y el juego solo la lee si el usuario la crea. Cambia los guantes **por jugador**: `<id jugador>, <guante izq>, <guante der>`; si falta el derecho se usa el izquierdo en ambas manos. El guante derecho se entrega ya reflejado (el juego lo vuelve a reflejar). PNG de 64x128; HD mayor (128x256, 256x512). El overlay de guantes de `skins/map.txt` es opcional y separado.
- **`skins/`:** textura de piel por jugador, como el Skinserver de KS6 (`<id jugador>, <piel>, <overlay>`). Aquí sirve para tatuajes y accesorios (vendaje en la mano): la imagen puede ser una piel completa o una capa con alfa que se compone encima de la piel original.
- **Balones y modelos:** `balls/map.txt` apunta a un `.glb` en `balls/mdl/` y su PNG; si falta el PNG, la textura integrada del `.glb`; si falta, la del juego. Igual para `faces/`, `hair/`, `boots/` cuando el archivo es `.glb`.
- **Estadios:** cada carpeta es un estadio (el césped va aquí). Interfaz y menús, en `afs/`.
- **Ids** de equipo y jugador: los de la base de datos del juego (`uni.txt` de KS6 es la referencia de equipos). `faces.c` ya mapea personaje -> id de jugador.
- **`afs/`:** equivale al AFS2FS de KS6 (carpeta con el nombre del `.afs` y miembros `<nombre>_<n>.bin`); aquí ya existe como `afs/<archivo>/<slot>.bin`.
- **`textures/`:** no forma parte del conjunto; si el usuario la crea, el juego la lee.
- Dimensiones de referencia de KS6 (para validar): piel 256x128 (HD 512x256, 1024x512), botas 170x256 (HD 340x512, 680x1024), guantes 64x128 (HD 128x256, 256x512), rostro 64x128 y 32x64, pelo 128x64 y 64x32, texturas de balón 256, 512 o 1024.

### 8.2 Solo PNG (se elimina `.pam`)

Decisión del usuario: todas las texturas son PNG (RGBA); el formato `.pam` desaparece.

- Cargador único con `stb_image.h` (dominio público), tope de 2048x2048 como hoy.
- Cambios de código previstos: `ge.c` §3b (`tr_scan`, `tr_lookup`, lector PAM), `faces.c`, `patch.c` (validación al importar), `tools/pech_*.py`, `tools/pech_faces.py`, `tools/chile_kits.py`, `tools/pes6_looks.py`, `tools/roster_update.py`, `tools/menu_background.py`, `tools/android_build.sh`, `tools/patch_test.sh`.
- Migración: `tools/pam2png.py` convierte los `.pam` de `mods/pech2026`; después se borra el lector PAM. `PES6_TEX_DUMP` vuelca PNG.
