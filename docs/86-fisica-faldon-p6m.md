# Fisica de camiseta y pantaloneta (cuerpos P6M)

- Misma logica y valores que la vista previa aprobada: subdivision por punto medio, peso por altura
  (definido por nosotros), 1.7 Hz, amortiguacion 0.11, 14 cm, inercia 0.55, viento, aleteo, gravedad.
- `runtime/common/p6mcloth.c`; se activa en `p6mbody.c` (uid 0: la malla movida no usa la ruta fija
  de GPU). `PES6_NO_CLOTH=1` la apaga.
- Sin colision con brazos ni piernas (la vista previa tampoco la aplicaba).
- Pruebas: `tools/p6mcloth_cmp.c` (contra el Python, < 0,002 cm) y `tools/p6mcloth_test.c` (149
  cuerpos). Sin probar en partido ni en telefono.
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
