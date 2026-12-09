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

## 8. Estructura de carpetas (estilo Kitserver 6, sin GDB)

Por categoría de contenido, directamente dentro del parche (`<mods>/<id>/`), sin la carpeta intermedia `GDB/`. Cada categoría trae un `map.txt` que enlaza un id del juego con su archivo, como Kitserver 6, y una carpeta o archivo por objeto.

```
<mods>/<id>/
  mod.json
  save/                          (como hoy)
  kits/<equipo>/                 ga gb (portero, con sus guantes) pa pb; gc pc... = kits extra; .png + map.txt
  skins/<id jugador>/            tatuajes y accesorios (vendaje...), ver 8.1
  faces/  hair/  boots/          un .glb por objeto (opcional .png con su nombre) + map.txt
  balls/  goals/  stadiums/      idem; el balón es la primera prueba
  crests/  adboards/  scoreboards/   solo .png
  afs/  commentary/              como hoy
```

Reglas:
- `map.txt`: `id = archivo` por línea (id de equipo, jugador o balón del juego). Sin `map.txt` valen los nombres `<id>.glb` / `<id>.png`.
- Un modelo `<nombre>.glb` usa antes `<nombre>.png` que su textura integrada; sin ninguno usa la del juego.
- El cargador de categorías es nuevo; `faces/` y `textures/` ya existen y se mantienen compatibles (`faces/<id>.png` (los `.pam` se eliminan, ver §8.2)).
- Los ids de equipo y jugador salen de la base de datos del juego (`faces.c` ya mapea personaje -> id), no de hashes: arregla el límite de Kitserver en `docs/38` §0.2 si se añade el gancho de equipación por equipo.

### 8.1 `skins/`: tatuajes y accesorios (sustituye a `players/`, `gloves/` y `textures/`)

- **`gloves/` no existe:** los guantes del portero van en la textura de su kit (`ga`, `gb`...).
- **Kits:** `kits/<nombre del equipo>/` con `ga gb` (portero), `pa pb` (jugadores) y letras más allá de b (`gc pc`...) para kits extra.
- **`skins/<id jugador>/`:** lo que se pinta encima de la piel de un jugador concreto: tatuajes, vendajes en la mano, etc. PNG con alfa:

```
skins/<id jugador>/
    <nombre>.png          capa con alfa (tattoo_brazo.png, vendaje_mano.png...)
    map.txt               nombre -> rectangulo (x,y,w,h) en la textura del cuerpo
```

- El id sale de `model_render` + `faces.c` (personaje -> ficha -> id), como las caras.
- Las capas se componen una vez al cargar sobre los texels de la piel y se entregan con `pes6_ge_set_tex_swap`.
- Pendiente: medir el despliegue UV de la piel (`PES6_GE_UVDUMP=f,128x64`) para saber dónde cae cada zona.
- `textures/` (reemplazo por hash) sigue siendo opcional: no se crea por defecto y solo se lee si el usuario la crea.

### 8.2 Solo PNG (se elimina `.pam`)

Decisión del usuario: todas las texturas de los parches son PNG (RGBA, con alfa); el formato `.pam` desaparece.

- Cargador único con `stb_image.h` (dominio público), tope de 2048x2048 como hoy.
- Cambios de código previstos: `ge.c` §3b (`tr_scan`, `tr_lookup`, lector PAM), `faces.c` (`faces/<id>.png`), `tools/pech_*.py` y `tools/pech_faces.py` (escriben PNG), `tools/patch_test.sh`, `patch.c` (validación al importar) y `docs/16`, `28`, `38`.
- Migración: `tools/pam2png.py` convierte los `.pam` de `mods/pech2026`; después se borra el lector PAM.
- `PES6_TEX_DUMP` vuelca PNG en vez de PAM.
