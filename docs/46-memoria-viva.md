# Memoria viva por Wi-Fi (sin adb)

Lo que hacía el depurador remoto de PPSSPP (leer y escribir la RAM del juego mientras corre), aquí
también, pero por HTTP y desde cualquier PC de la misma Wi-Fi. Sirve para mirar datos que en un volcado a
posteriori ya no están: la pila de escenas, los jugadores, el balón, el marcador, un contador que se
sospecha.

## Encenderlo

```
# /sdcard/PES6Recomp/env.txt
PES6_DEBUG_SERVER=1
#PES6_DEBUG_PORT=8080
```

Al arrancar, el log dice `dbgmem: memory service on port 8080`. Sin la variable no se abre nada.

## Recursos

| Petición | Devuelve |
|---|---|
| `GET /mem?addr=0x08A2BDD0&len=64` | volcado hexadecimal con ASCII (hasta 128 KB) |
| `GET /ram.bin?addr=0x08800000&len=N` | los bytes, en crudo (hasta 64 MB, en streaming) |
| `POST /poke?addr=0x08A2BDD0` (cuerpo en hex) | escribe en la memoria del invitado |
| `GET /` | ayuda |

Las direcciones son las del invitado, las mismas que en PPSSPP: `0x08800000` RAM de usuario,
`0x09xxxxxx` VRAM, `0x00010000` scratchpad.

## Cliente

```
tools/pes6_mem.py read 0x089ECF88 64          # pila de escenas
tools/pes6_mem.py dump ram.bin 0x08800000 0x100000
tools/pes6_mem.py poke 0x08A2BDD0 0000803F
tools/pes6_mem.py info
tools/pes6_mem.py read 0x08A2BDD0 64 --host 192.168.1.7
```

Direcciones de partida en `docs/21-partido-estructuras.md`.

## Por qué no cuesta nada al juego

Un hilo aparte, una conexión a la vez, y lecturas por bloques de 256 KB (`psp_mem_read_block`). Si no se
usa, no hay ni hilo ni socket: el servicio solo existe con `PES6_DEBUG_SERVER=1`.
