# Comentarista (guion del PES6 de PS2)

Tomado de `Yotakon/PES-PSP`, rama `prx-pes6comm-v2`, commit c6b93e1 (`pes6comm/src`): `ps2tree` (intérprete
del guion), `bank` (directorio del banco AFS) y `adx` (decodificador). El director del plugin todavía no se trae: como en el PS2, la lógica correrá una vez por paso,
y los ganchos (`pes6_hooks.h`) solo reconstruirán datos que la PSP no guarda.

Todavía no está en la compilación de la app. El guion (`commentary.ps2`) y el banco (`s_sound.afs`) salen del
juego del usuario y no van en el repo ni en el APK.

Pruebas: `make -C tools/comm_tests`.

## Voz (2026-12-22)
`voice.c` descodifica el clip en el hilo del juego y `audio.c` lo suma a la mezcla antes del volumen general y el limitador. Aún no lo
llama nadie (falta el director). El corte es el del PS2 (`FUN_002509b8` y `FUN_002503e0`): 6 actualizaciones de 1/60 s a volumen `(6 − n) / 6`; el PAL a 50 Hz las haría en 0,12 s en vez de 0,1 s. El corte suave (orden `0xE`, `FUN_00252c20`) no toca la frase que suena.

`adx.c` descodifica como el ejecutable del PS2: coeficientes en float truncados hacia cero (`FUN_00159EC8`: 6687 y −2729) y escala + 1
(`FUN_0015AA80`). El código del plugin `pes6comm` tenía los dos valores distintos. Los 13 127 clips de `s_sound.afs` coinciden muestra a
muestra con la transcripción del PS2 de `test_adx.c`; ningún clip del guion es estéreo.
