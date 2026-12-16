#!/usr/bin/env python3
"""Prueba de la logica de falta PES5/PES6 con el cheat CWCheat en PPSSPPHeadless (ULES00476).

Conecta al depurador WebSocket de un PPSSPPHeadless que ya tenga aplicado
tools/referee_pes5/ULES00476_pes5.ini y este en un partido (escena 8). Inyecta un ticket
de falta tipo 3 con estado de balon 2 (el PES6 lo rechaza con codigo 3; el PES5 devuelve 1
inmediato), lee los contadores de la cueva (0x09E00000) y restaura el estado tocado.

Uso:
    python3 tools/referee_pes5/test_foul.py --port 28170 --mode 0 --expect 3
    python3 tools/referee_pes5/test_foul.py --port 28171 --mode 1 --expect 1
"""
import argparse
import base64
import struct
import sys
import time
import os

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
import ppsspp_drive as drive  # noqa: E402

DATA = 0x09E00000
HOOK = 0x08FAEC18
HOOK_J = 0x0A780406
BALL_PTR = 0x089C43F4


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--port', type=int, required=True, help='puerto --debugger-run de PPSSPPHeadless')
    ap.add_argument('--mode', type=int, choices=(0, 1), required=True, help='0=PES6 original, 1=PES5')
    ap.add_argument('--expect', type=int, choices=range(7), help='codigo esperado (3 PES6, 1 PES5)')
    ap.add_argument('--wait', type=float, default=8.0, help='segundos maximos esperando al hook')
    a = ap.parse_args()
    c = None
    for _ in range(80):
        try:
            c = drive.Client(a.port)
            break
        except Exception:
            time.sleep(0.25)
    if not c:
        sys.exit('no se pudo conectar al depurador en %d' % a.port)

    def rd(addr, n):
        return c.read(addr, n)

    def wr(addr, data):
        m = c.call('memory.write', {'address': addr,
                                    'base64': base64.b64encode(data).decode()}, timeout=5)
        if not m:
            raise RuntimeError('memory.write fallo en 0x%08X' % addr)

    def dat():
        b = rd(DATA, 64)
        return struct.unpack('<16I', b) if b and len(b) == 64 else None

    t0 = time.time()
    while time.time() - t0 < a.wait:
        h = rd(HOOK, 4)
        d0 = dat()
        if h and struct.unpack('<I', h)[0] == HOOK_J and d0 and d0[1] > 2:
            break
        time.sleep(0.2)
    else:
        sys.exit('el hook del cheat no esta activo (0x08FAEC18 != 0x%08X) o no corre el partido' % HOOK_J)

    wr(DATA, struct.pack('<I', a.mode))
    time.sleep(0.25)
    before = dat()
    ball = struct.unpack('<I', rd(BALL_PTR, 4))[0]
    if not ball:
        sys.exit('puntero del balon nulo')
    orig = {addr: rd(addr, n) for addr, n in (
        (0x090BAC30, 1), (0x090BAC31, 1), (0x090BAC32, 1), (0x090BAC33, 1),
        (0x090BAC38, 2), (0x08A2F619, 1), (0x08A2F61A, 1), (ball + 0x84, 2), (0x08A3FC53, 1))}

    # Flag de tarjeta que mira la rama tipo 3 de PES 6 (decision 1): a cero para que
    # caiga a la decision 3 (rechazada con codigo 3 si 088FBFD4()==0).
    prec = 0x08A2BDD0 + 1 * 0x240
    slot = rd(prec + 0x11, 1)[0]
    team = rd(prec + 0x12, 1)[0]
    cardflag = slot * 0x348 + team * 0x6900 + 0x08A3022D
    orig[cardflag] = rd(cardflag, 1)
    # Ticket tipo 3, toque de balon 2, ultimo toque = objetivo, sin ventaja.
    wr(0x090BAC30, b'\x00')
    wr(0x090BAC31, b'\x03')
    wr(0x090BAC32, b'\x01')
    wr(0x090BAC33, b'\x02')
    wr(0x08A2F619, b'\x02')
    wr(0x08A2F61A, b'\x00')
    wr(ball + 0x84, struct.pack('<h', 2))
    wr(0x08A3FC53, b'\x00')  # 088FBFD4()==0 -> PES6 decision 3 devuelve 3 seguro
    wr(cardflag, b'\x00')
    wr(0x090BAC38, struct.pack('<H', 1))
    time.sleep(0.4)
    after = dat()
    counts = after[3:10] if after else ()
    bcounts = before[3:10]
    # El codigo de decision se ve en las cuentas: cualquier codigo 1..6 que suba es el ticket.
    hit = [c for c in range(1, 7) if after and after[3 + c] > bcounts[c]]
    last_code = hit[0] if hit else (0 if (after and after[3] > bcounts[0]) else None)
    # Restaurar lo minimo para no dejar el partido tocado.
    for addr, data in orig.items():
        try:
            wr(addr, data)
        except Exception:
            pass
    time.sleep(0.2)
    print('mode=%d calls=%d..%d last_code=%d counts0..6=%s' %
          (a.mode, before[1], after[1] if after else -1, last_code, list(counts)))
    if last_code is None:
        sys.exit('sin lectura de contadores')
    if a.expect is not None and last_code != a.expect:
        sys.exit('codigo %d != esperado %d' % (last_code, a.expect))
    return 0


if __name__ == '__main__':
    sys.exit(main())
