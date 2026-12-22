# Comentarista (guion del PES6 de PS2)

Tomado de `Yotakon/PES-PSP`, rama `prx-pes6comm-v2`, commit c6b93e1 (`pes6comm/src`): `ps2tree` (intérprete
del guion), `bank` (directorio del banco AFS) y `adx` (decodificador). El director del plugin todavía no se trae: como en el PS2, la lógica correrá una vez por paso,
y los ganchos (`pes6_hooks.h`) solo reconstruirán datos que la PSP no guarda.

Todavía no está en la compilación de la app. El guion (`commentary.ps2`) y el banco (`s_sound.afs`) salen del
juego del usuario y no van en el repo ni en el APK.

Pruebas: `make -C tools/comm_tests`.
