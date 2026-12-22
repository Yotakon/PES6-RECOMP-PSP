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
