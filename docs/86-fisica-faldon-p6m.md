# Fisica de camiseta y pantaloneta (cuerpos P6M)

> **Retirada el 29/12/2026**: la física de camisetas ya no existe en el código. Este documento queda como registro.

- Misma logica y valores que la vista previa aprobada: subdivision por punto medio, peso por altura
  (definido por nosotros), 1.7 Hz, amortiguacion 0.11, 14 cm, inercia 0.55, viento, aleteo, gravedad.
- `runtime/common/p6mcloth.c`; se activa en `p6mbody.c` (uid 0: la malla movida no usa la ruta fija
  de GPU). `PES6_NO_CLOTH=1` la apaga.
- Colision con brazos y piernas desde el 26/12/2026 (ver abajo).
- Pruebas: `tools/p6mcloth_cmp.c` (contra el Python, < 0,002 cm) y `tools/p6mcloth_test.c`
  (149 cuerpos). Sin probar en partido ni en telefono.
- Coste en PC: ~0,4 ms por jugador y cuadro de 30.

## Solo la mueve el jugador (22/12/2026)

A diferencia de la vista previa no hay viento: el aire es solo el de la velocidad del jugador. Con la
pose sin cambios (repetición en pausa, gire lo que gire la cámara) la tela se congela. Tras un corte
(el jugador dejó de dibujarse) aparece ya asentada por su peso en vez de caer y rebotar.

## Simulación en hilos aparte (22/12/2026)

Dos hilos calculan la tela; el que dibuja entrega la pose y usa el último resultado terminado (un
cuadro de retraso). Mismo cálculo: en host, malla asíncrona en f = malla síncrona en f-1 (diferencia 0),
y el hilo que dibuja pasa de 5,28 a 0,17 ms por cuadro con 26 jugadores. TSan sin avisos.
`PES6_CLOTH_SYNC=1` vuelve al cálculo en el mismo hilo; la línea `tela: … ms en hilos` del registro
dice cuánto cuesta en el teléfono.

## Ajuste

Jugabilidad > Física de camisetas (`shirt_physics`), apagada por defecto.

## La cámara no mueve la tela (2026-12-22)

El juego entrega los huesos **relativos a la cámara** (la vista del GE es la identidad; medido en el
emulador de CI: la cadera subía y bajaba con la cámara y, al restarle la vista, queda a altura
constante). El supuesto anterior de que la pose llegaba en el campo era falso. Ahora cada rig
guarda la vista con la que se compuso y la tela se simula con `vista^-1 * pose`, de modo que la
gravedad apunta siempre al suelo y girar la cámara no empuja nada. Cambios por debajo de 1 mm se
tratan como pose quieta (redondeo al restar la cámara). Prueba: `tools/p6mbody_camara_test.c`.

## Tela en la GPU (Vulkan)

`shaders/cloth.comp` hace los subpasos de `p6mcloth_substep` y `ge.vert` (modo 2) suma el resultado a la
malla fija. La CPU solo decide el paso (`p6mcloth_prepare`: reinicio, pausa, aceleración, reloj).
`PES6_GPU_CLOTH=0` la devuelve a la CPU; sin Vulkan o sin cola de cómputo se queda en la CPU.

Los dos relojes del aleteo se pasan reducidos a una vuelta (el `sin()` de un móvil pierde precisión con
ángulos grandes). La GPU y la CPU no dan números idénticos al correr: el método amplifica el redondeo
(la CPU contra sí misma, moviendo un valor de la pose un paso de `float`, se separa lo mismo).

## Lotes de tela en Vulkan (25/12/2026)

- **Causa de los bajones con la tela ya en GPU** (`pes6.log`, Adreno 650): `cloth_vk_record`
  hacía un dispatch por jugador, pase y subpaso. Con 22 jugadores y 2 subpasos eran
  `22 * 2 * 11 = 484` dispatches por cuadro (y `22 * 60 * 11 = 14 520` en el settle de
  reinicio de la tela). Al caer un cuadro a 2 vblanks, `p6mcloth_prepare` pide 4 subpasos
  y duplica ese registro en el hilo GE; el cuadro sigue pasando de 16,7 ms y se queda
  realimentado a 30 fps (en el log, el resto del hilo GE pasaba de ~2 ms a 6–9 ms).
- **Arreglo:** `cloth_vk_record` guarda una tabla de trabajos por tela en la arena (en la
  zona libre del frame, creciendo desde el final) y hace **un dispatch por pase** con rejilla
  `(elementos/64, nº de trabajos)`. `cloth.comp` saca su entrada de la tabla con
  `jobs - (gl_WorkGroupID.y + 1) * 152`, y el push constant queda en `{pass, k, jobs}`.
  Mismos valores, mismo orden de pases, relojes y redondeo que antes. Quedan 24 dispatches
  por cuadro normal (2 subpasos) y 662 en un settle de 60.
- **Prueba:** `glslangValidator` compila `cloth.comp`; `ge.c` con `PES6_USE_VK` pasa la
  comprobación de sintaxis del CI. Falta probarlo en el teléfono con APK nueva.


## Colision de la tela con brazos y piernas (26/12/2026)

- **Causa del clipping:** `p6mcloth` no colisionaba con nada; la camisa y la pantaloneta podian
  atravesar la piel del tronco, brazos y piernas. Las mangas tienen `wt = 0` (siguen al hueso,
  no se simulan); la colision se aplica a los nodos de camisa y pantaloneta con `wt > 0.02`.
- **Colisionador exacto:** no se inventa geometria: se usan los triangulos de piel del **nodo
  `0x65`** del mismo cuerpo P6M (tronco cat 12, piernas 6/7, brazos 3/31/30/23, munecas/manos
  y cuello). Se eliminan duplicados por vertice y se guardan `cv` (indice al modelo) y `ct`
  (triangulos). Cada cuadro se pielan con la **misma** `pose` que la tela, en espacio de mundo.
- **Normales:** las normales P6M miran hacia dentro; el signo exterior por triangulo se deduce
  de `dot(cross(a,b,c), n0+n1+n2)` (`-1` si el cross ya es interior). En `collide_update` se
  multiplica por el signo del determinante de la matriz de piel del vertice (las poses con
  espejo, como la del test `diag(0.5,-0.5,0.5)`, invierten el winding) y se guardan normal
  unitaria, plano y caja de cada triangulo.
- **Rejilla y coste:** hash de 4096 celdas de 32 u de mundo; cada triangulo se inserta en las
  celdas de su caja + margen `0.75 u` (~3,6 mm a escala 0.5). `collide_project` descarta por
  caja y plano antes de proyectar; si el punto esta dentro del triangulo lo empuja a `margen`
  por la normal, y si esta fuera usa el lado/vertice mas cercano a menos de `margen`. Se aplica
  una vez por subpaso, al final de las 4 iteraciones de aristas.
- **Pruebas:** `tools/p6mcloth_test.c` con los 149 cuerpos PC: movimiento max **14,00 cm**,
  **0 fallos**; el tope blando de 14 cm se supera como mucho 0,264 cm por el margen de
  colision (0,358 cm), por lo que la prueba admite `+0,36 cm`. Con `body0996` PS2 y PC:
  max 13,96 cm, 0 fallos; ASAN+UBSAN sin avisos. `game_bridge_test --body-tex --cloth`
  (22 telas) OK. Sobre este telefono el coste de `p6mcloth_test` pasa de 0,78 s a 0,94 s
  por cuerpo (240 cuadros, ~+20 %).
- **Pendiente:** `cloth.comp` (tela en GPU del GE) aun no replica esta colision; el 3D de P6VK
  usa el camino CPU del puente (`p6mcloth_step`, con colision). En el GE de respaldo se puede
  forzar `PES6_GPU_CLOTH=0` para usar la CPU con la misma colision.

## Tela con el LOD lejano de 13 huesos (27/12/2026)

- `cloth_pose` (`render_bridge.c`) recibe el flag `low13` del rig capturado: en el modelo PSP
  de 13 huesos las ranuras 0..11 y 12=cabeza (`t1_16`) son las validas y los huesos
  ausentes (pies 12/13, antebrazos/manos 14/15/17/18) heredan la matriz ya calculada de su
  ancestro presente (4/5/9/10). Sin esto los vertices de tela de esos huesos se estiraban
  (lineas blancas verticales en la captura headless 8@530 con 22 telas); con la herencia la
  captura queda limpia (`cuadro 481: jugadores 22 cuerpos 22 inner 0 tela 22`). Detalle en
  `docs/92`.
