#!/usr/bin/env python3
"""Volcado de la RAM de un PES 6 que corre en PPSSPPHeadless, por el depurador WebSocket.

El PPSSPPHeadless permite abrir su depurador (`--debugger-run PUERTO`) mientras el juego corre; el
protocolo es el mismo que usa `tools/ppsspp_ws.py` (memory.read con el binario en base64). Este
volcado sirve para buscar cosas que en el port no se ven (por ejemplo el rig de 19 huesos de los
cuerpos PS2): es la RAM tal cual la tiene el juego en ese instante.

Uso:
    PPSSPPHeadless juego.iso --debugger-run 27999 --press "..." &
    python3 tools/ppsspp_ramdump.py --port 27999 --out build/ppsspp_ram/ram.bin
    python3 tools/find_rig.py build/ppsspp_ram/ram.bin

Por defecto vuelca la RAM de usuario entera (0x08800000, 32 MB). Con --addr/--size se puede
volcar otra región (la scratchpad, p. ej.).
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppsspp_ws  # noqa: E402

MAIN_RAM = 0x08800000
MAIN_SIZE = 0x02000000


def read_chunk(s, addr, size, retries=6):
    """memory.read con reintentos: el depurador a veces tarda o manda eventos (input.analog)."""
    for i in range(retries):
        b = ppsspp_ws.read_bytes(s, addr, size)
        if b is not None and len(b) == size:
            return b
        time.sleep(0.05)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, required=True, help="puerto del depurador (--debugger-run)")
    ap.add_argument("--out", required=True, help="archivo donde dejar el volcado (binario)")
    ap.add_argument("--addr", type=lambda v: int(v, 0), default=MAIN_RAM,
                    help="dirección de inicio (por defecto 0x08800000)")
    ap.add_argument("--size", type=lambda v: int(v, 0), default=MAIN_SIZE,
                    help="bytes a volcar (por defecto 0x02000000, la RAM de usuario)")
    ap.add_argument("--chunk", type=lambda v: int(v, 0), default=0x10000,
                    help="tamaño de cada lectura (por defecto 0x10000)")
    ap.add_argument("-q", "--quiet", action="store_true", help="sin progreso")
    a = ap.parse_args()
    if a.size <= 0 or a.chunk <= 0:
        ap.error("--size y --chunk tienen que ser mayores que 0")

    s = ppsspp_ws.connect(a.port)
    tmp = a.out + ".part"
    got = 0
    t0 = time.time()
    with open(tmp, "wb") as f:
        for off in range(0, a.size, a.chunk):
            n = min(a.chunk, a.size - off)
            b = read_chunk(s, a.addr + off, n)
            if b is None:
                os.unlink(tmp)
                sys.exit("sin respuesta del depurador en 0x%08X (%d bytes)" % (a.addr + off, n))
            f.write(b)
            got += len(b)
            if not a.quiet:
                pct = 100.0 * got / a.size
                sys.stderr.write("\r[ramdump] %5.1f %%  %d/%d MB  %.0f s" %
                                 (pct, got >> 20, a.size >> 20, time.time() - t0))
                sys.stderr.flush()
    s.close()
    os.replace(tmp, a.out)
    if not a.quiet:
        sys.stderr.write("\n")
    print("[ramdump] %s: %d bytes desde 0x%08X (%.0f s)" %
          (a.out, got, a.addr, time.time() - t0))
    return 0


if __name__ == "__main__":
    sys.exit(main())
