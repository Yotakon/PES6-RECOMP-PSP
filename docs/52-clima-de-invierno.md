# 52. Clima del partido (lluvia, nieve, nublado)

`runtime/common/weather.c`. La PSP guarda el clima (0x089F5F75: 0 despejado, 1 lluvia, 2 nieve) pero no
dibuja nada: aquí se dibuja lo de PS2 (SLES-54362: lluvia 0x184A60..0x185050, nieve 0x183F10..0x1845E0).

- **Amistoso en invierno**: nunca despejado. 15 % nublado; el resto, lluvia o nieve a partes iguales,
  fuerte o leve. Se aplica con el gancho `scene3d_set_flags` (0x088390A4): la carga del partido pone la
  configuración (0x08A2F3CF) a 0 después del menú.
- **Liga Máster**: se respeta lo que elija el juego; fuerte o leve al azar.
- **Dibujo**: tras la escena y antes del HUD (`pes6_ge_set_overlay`). La cámara es la matriz de la
  geometría fija (los modelos animados llegan ya en espacio de vista: y hacia abajo, z al frente).
- **Como PS2**: cajas, velocidades, cantidades (72 gotas, 42 copos), viento e intensidad. Leve: 16 copos
  (0x184530) y la lluvia variable de 0x185670 (de 72 a 0 y vuelta, una gota cada 61 pasos, cambia cada
  2 o 3 min). En PS2 esas dos las activa 0x2D70D0 cuando 0x592730 vale 3 (no identificado).
- **No es PS2**: la elección en amistoso (pedida: nunca despejado, 15 % nublado) y el velo del nublado;
  el copo es un hexágono suave en vez de su textura.
- **Falta**: salpicaduras. En PS2 no nacen de las gotas: game.ovl las crea en los pies de los jugadores
  y con el balón (llamada a 0x186470 en 0x99F8BC y 0x99FDD0, dibujo 0x18DB60). Tampoco estadio mojado
  o nevado ni vaho.
- **Pruebas**: `PES6_WEATHER=rain|rain_light|snow|snow_light|overcast` fuerza el invierno y el clima.
