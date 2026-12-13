# `vudisasm.py` — desensamblador del VU micro de PS2

Desensambla las instrucciones de 64 bits de la memoria de microcódigo del VU0/VU1
(lower + upper en paralelo). Las tablas de opcodes, registros, máscaras e inmediatos
están portadas de PCSX2 (`pcsx2/DebugTools/DisVUmicro.h`, `DisVUops.h`,
`DisVU1Micro.cpp`), que es la referencia que usa el emulador.

```
python3 tools/vu/vudisasm.py <fichero> --off 0x2BE000 --len 32     # desensamblar
python3 tools/vu/vudisasm.py <fichero> --scan                      # puntuar ventanas
python3 tools/vu/vudisasm.py <fichero> --off 0x2BE000 --dump v.bin # extraer el bloque
python3 tools/vu/vudisasm.py --selftest
```

- **Orden en memoria**: lower en `+0`, upper en `+4` (el `NOP` del upper es
  `0x000002FF`; con `--lower-first` si el volcado va al revés).
- **Upper**: opcode en los 6 bits bajos, `Fd/Fs/Ft` en 6/11/16, máscara `xyzw` en
  21..24, y flags *E D T M I* en 31..27.
- **Lower**: opcode en `>>25` (7 bits); las familias `0x40` (lower op) y las T3
  (`0x3C..0x3F` del campo bajo) como en PCSX2.
- Las instrucciones con el bit **E** (fin de microprograma) se marcan `[E]`; si el
  opcode coincide con una entrada nula de la tabla salen como `*** bad op ***`.

## Dónde está el microcódigo en el ELF de PES 6 PS2

`SLES_543.62` / `SLUS_219.42` llevan el microprograma del VU1 en ~`0x2BE000`–`0x2C4000`
(24 KB, sin alinear a 16 KB): es el **kernel de unpack de VIF1** (`XTOP`, `ILW`,
`LQ`, `JALR`, `IBNE`), con los `upper` a `NOP`. Se localiza porque es la única zona
del ELF con densidad alta de NOPs (`--scan` y el conteo de `0x000002FF`).

El programa de **skinning** del VU1 (el que aplica las 19 matrices y hace `XGKICK`)
no aparece en el ELF ni en `over_PS2.afs`: tiene que venir de otro módulo o de un
volcado en ejecución (savestate de PCSX2 → 16 KiB de micro del VU1).
