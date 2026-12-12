#!/usr/bin/env python3
"""Maneja un PES 6 que corre en PPSSPPHeadless por el depurador WebSocket: escena, pulsaciones,
volcado de RAM y camino hasta un partido.

El depurador del PPSSPPHeadless (`--debugger-run PUERTO`) acepta `input.buttons.press` con
duración en cuadros emulados, así que aquí se juega al juego como en la consola y se mira la pila
de escenas (`0x089ECF88`, la misma del port) para saber dónde está. Con eso se llega a un partido
sin depender de tiempos de reloj, y en el partido se vuelca la RAM (para buscar el rig de los
cuerpos PS2, `tools/find_rig.py`) o se guarda un estado para no repetir el camino.

Uso:
    PPSSPPHeadless ULES00476.iso --debugger-run 28005 &
    python3 tools/ppsspp_drive.py --port 28005 scene
    python3 tools/ppsspp_drive.py --port 28005 press start 4
    python3 tools/ppsspp_drive.py --port 28005 match --state-out build/ppsspp_ram/match.ppst
    python3 tools/ppsspp_drive.py --port 28005 dump build/ppsspp_ram/ram.bin

El camino al partido es el del guion de referencia del port (`tools/ref_match.sh`): las pulsaciones
de la escena 4 van por el cuadro de la escena, que avanza igual en el juego emulado.
"""
import argparse
import base64
import json
import os
import socket
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ppsspp_ws  # noqa: E402

SCENE = 0x089ECF88
# (cuadro de la escena 4, botón, cuadros que se mantiene) del guion de referencia
REF_4 = [
    (631, "cross", 4), (1031, "cross", 4), (1431, "cross", 4), (1731, "right", 4),
    (1931, "down", 4), (2131, "cross", 4), (2431, "cross", 4), (2631, "down", 4),
    (2781, "right", 4), (2931, "cross", 4), (3131, "right", 4), (3281, "cross", 4),
    (3631, "cross", 4), (4031, "cross", 4),
]


class Client:
    def __init__(self, port):
        self.s = ppsspp_ws.connect(port)
        self.ticket = 0
        self.s.settimeout(0.5)

    def _next(self):
        self.ticket += 1
        return self.ticket

    def _recv(self, wait=0.5):
        self.s.settimeout(wait)
        try:
            msg = ppsspp_ws.recv_message(self.s)
        except (socket.timeout, TimeoutError, OSError):
            return None
        if not msg:
            return None
        try:
            return json.loads(msg)
        except ValueError:
            return None

    def call(self, event, params=None, timeout=30.0):
        t = self._next()
        msg = {"event": event, "ticket": t}
        if params:
            msg.update(params)
        ppsspp_ws.send_text(self.s, json.dumps(msg))
        end = time.time() + timeout
        while time.time() < end:
            m = self._recv(0.5)
            if m and str(m.get("ticket")) == str(t):   # input.buttons.press lo devuelve como cadena
                return m
        return None

    def send(self, event, params=None):
        """Sin respuesta esperada (broadcasts aparte)."""
        msg = {"event": event}
        if params:
            msg.update(params)
        ppsspp_ws.send_text(self.s, json.dumps(msg))

    def read(self, addr, size, timeout=10.0):
        m = self.call("memory.read", {"address": addr, "size": size}, timeout)
        if not m:
            return None
        b = m.get("base64")
        if isinstance(b, str):
            return base64.b64decode(b)
        if isinstance(m.get("hex"), str):
            return bytes.fromhex(m["hex"])
        return None

    def scene(self):
        b = self.read(SCENE, 16)
        if not b or len(b) < 4:
            return None, 0
        st, fr = struct.unpack_from("<II", b, 0)
        return st, fr

    def press(self, button, frames=4):
        m = self.call("input.buttons.press", {"button": button, "duration": max(1, frames)},
                      timeout=5.0 + frames * 0.2)
        return m is not None and "error" not in (m or {})

    def hold(self, buttons):
        self.send("input.buttons.send", {"buttons": {b: True for b in buttons}})

    def release(self, buttons):
        self.send("input.buttons.send", {"buttons": {b: False for b in buttons}})


def wait_scene(c, targets, timeout=600.0, poll=0.2):
    end = time.time() + timeout
    while time.time() < end:
        st, fr = c.scene()
        if st in targets:
            return st, fr
        time.sleep(poll)
    return None, 0


def cmd_match(c, args):
    """Boot -> título -> menú -> partido, pulsando según la escena (y el cuadro en la 4)."""
    t0 = time.time()
    st, fr = c.scene()
    print("[drive] escena %s cuadro %d" % (st, fr))
    # 1: boot-check; 2: logos/intro (se saltan con un botón)
    while st in (0, 1, 2):
        if st == 1:
            c.press("cross", 10)                 # el boot-check pasa con cruz tras ~10 s
        else:
            c.press("cross", 10)
            c.press("start", 10)
        time.sleep(0.8)
        st, fr = c.scene()
        if time.time() - t0 > 300:
            break
    print("[drive] tras el arranque: escena %s cuadro %d" % (st, fr))
    # 3: título
    for _ in range(20):
        if st == 3:
            c.press("start", 4)
        else:
            break
        time.sleep(0.8)
        st, fr = c.scene()
    st, fr = wait_scene(c, (4,), timeout=60)
    if st != 4:
        print("[drive] no se llegó al menú (escena %s)" % st)
        return 1
    print("[drive] menú principal, escena 4 cuadro %d" % fr)
    # 4: el guion de referencia, por cuadro de la escena
    i = 0
    last = fr
    while i < len(REF_4):
        st, fr = c.scene()
        if st != 4:
            break
        if fr < last:
            last = fr
        target, button, frames = REF_4[i]
        if fr >= target:
            c.press(button, frames)
            print("[drive] escena 4 cuadro %d: %s" % (fr, button))
            i += 1
        time.sleep(0.05)
    # 5/8: carga y partido
    st, fr = wait_scene(c, (5, 8), timeout=180)
    print("[drive] escena %s cuadro %d" % (st, fr))
    if st == 5:
        st, fr = wait_scene(c, (8,), timeout=180)
        print("[drive] partido: escena %s cuadro %d" % (st, fr))
    if st != 8:
        return 1
    if args.state_out:
        m = c.call("game.state.save", {"path": os.path.abspath(args.state_out), "wait": True},
                   timeout=120)
        print("[drive] estado guardado en %s (%s)" % (args.state_out, m is not None))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, required=True)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("scene")
    p = sub.add_parser("press")
    p.add_argument("button")
    p.add_argument("frames", nargs="?", type=int, default=4)
    p = sub.add_parser("dump")
    p.add_argument("out")
    p.add_argument("--addr", type=lambda v: int(v, 0), default=0x08800000)
    p.add_argument("--size", type=lambda v: int(v, 0), default=0x02000000)
    p.add_argument("--chunk", type=lambda v: int(v, 0), default=0x20000)
    p = sub.add_parser("match")
    p.add_argument("--state-out")
    a = ap.parse_args()

    c = Client(a.port)
    if a.cmd == "scene":
        st, fr = c.scene()
        print("escena %s cuadro %d" % (st, fr))
        return 0 if st is not None else 1
    if a.cmd == "press":
        ok = c.press(a.button, a.frames)
        print("[drive] %s %d cuadros: %s" % (a.button, a.frames, "ok" if ok else "sin respuesta"))
        return 0 if ok else 1
    if a.cmd == "match":
        return cmd_match(c, a)
    if a.cmd == "dump":
        got = 0
        tmp = a.out + ".part"
        t0 = time.time()
        with open(tmp, "wb") as f:
            for off in range(0, a.size, a.chunk):
                n = min(a.chunk, a.size - off)
                b = c.read(a.addr + off, n)
                if not b or len(b) != n:
                    os.unlink(tmp)
                    print("[drive] sin respuesta en 0x%08X" % (a.addr + off))
                    return 1
                f.write(b)
                got += len(b)
                sys.stderr.write("\r[drive] %d/%d MB  %.0f s" %
                                 (got >> 20, a.size >> 20, time.time() - t0))
                sys.stderr.flush()
        os.replace(tmp, a.out)
        print("\n[drive] %s: %d bytes desde 0x%08X" % (a.out, got, a.addr))
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main())
