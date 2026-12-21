#!/usr/bin/env python3
"""Test ULES00476_arbitro.ini on PPSSPPHeadless (--debugger=PORT, cheats on, the .ini installed).

Every comparison runs the console's own code twice from the same memory: through the hooked entry,
and through the original entry after applying by hand what runtime/common/referee.c changes."""
import argparse, base64, json, os, select, struct, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
import ppsspp_drive as drive  # noqa: E402

DATA, STOP = 0x09E00000, 0x09E00800
TICKET, RESOLVER = 0x08FAEC80, 0x08FB0B70
FRAME = 0x08814980           # EBOOT: runs every frame of the match (waits for the vblank)
REF, BIAS, TOUCH, PLAYERS = 0x090BAC96, 0x090B9C10, 0x08A2F619, 0x08A2BDD0
TABLE = 0x089C51A4
OFFS = (0, 1, 3, 4, 5, 0x0E, 0x0F, 0x10, 0x11, 0x12)
REGIONS = ((0x090B0000, 0x10000), (0x08A20000, 0x20000))
ARGS = ('a0', 'a1', 'a2', 'a3', 't0', 't1', 't2', 't3')


class Client(drive.Client):
    """drive.Client loses the rest of a frame that arrives in pieces; this one reads whole frames."""

    def _exact(self, n):
        buf = b''
        while len(buf) < n:
            piece = self.s.recv(n - len(buf))
            if not piece:
                raise ConnectionError('debugger closed the connection')
            buf += piece
        return buf

    def _recv(self, wait=0.5):
        if not select.select([self.s], [], [], wait)[0]:
            return None
        self.s.settimeout(30)
        data = b''
        while True:
            b0, b1 = self._exact(2)
            n = b1 & 0x7F
            if n >= 126:
                n = int.from_bytes(self._exact(2 if n == 126 else 8), 'big')
            data += self._exact(n)
            if b0 & 0x80:
                break
        try:
            return json.loads(data.decode('utf-8', 'replace'))
        except ValueError:
            return None


class Game:
    def __init__(self, c):
        self.c = c

    def rd(self, a, n):
        out = b''
        while len(out) < n:
            b = self.c.read(a + len(out), min(n - len(out), 0x8000), timeout=30)
            assert b, 'memory.read %08X' % a
            out += b
        return out

    def wr(self, a, data):
        for i in range(0, len(data), 0x8000):
            m = self.c.call('memory.write', {'address': a + i, 'base64': base64.b64encode(
                data[i:i + 0x8000]).decode()}, timeout=30)
            assert m and m.get('event') != 'error', 'memory.write %08X' % (a + i)

    def u32(self, a):
        return struct.unpack('<I', self.rd(a, 4))[0]

    def status(self):
        return self.c.call('cpu.status', timeout=10) or {}

    def wait_stop(self, pc=None, timeout=30.0):
        end = time.time() + timeout
        while time.time() < end:
            s = self.status()
            if s.get('stepping') and (pc is None or s.get('pc') == pc):
                return True
            time.sleep(0.01)
        return False

    def bp(self, a, on=True):
        self.c.call('cpu.breakpoint.' + ('add' if on else 'remove'), {'address': a}, timeout=10)

    def regs(self):
        m = self.c.call('cpu.getAllRegs', timeout=10)
        cat = m['categories'][0]
        return dict(zip(cat['registerNames'], cat['uintValues']))

    def set(self, name, value):
        m = self.c.call('cpu.setReg', {'name': name, 'value': value & 0xFFFFFFFF}, timeout=10)
        assert m and m.get('event') != 'error', 'cpu.setReg %s %r' % (name, m)

    def guest_call(self, fn, args, **regs):
        """Call fn from the current stop; returns v0.  Registers come back as they were."""
        saved = self.regs()
        for n, v in zip(ARGS, args):
            self.set(n, v)
        for n, v in regs.items():
            self.set(n, v)
        self.set('ra', STOP)
        self.set('pc', fn)
        self.c.send('cpu.resume')
        assert self.wait_stop(STOP), 'call to %08X did not return' % fn
        v0 = self.regs()['v0']
        for n, v in saved.items():
            if n not in ('zero', 'pc'):
                self.set(n, v)
        self.set('pc', saved['pc'])
        return v0

    def snap(self):
        return [self.rd(a, n) for a, n in REGIONS]

    def restore(self, s):
        for (a, n), old in zip(REGIONS, s):
            new = self.rd(a, n)
            for i in range(0, n, 0x100):
                if new[i:i + 0x100] != old[i:i + 0x100]:
                    self.wr(a + i, old[i:i + 0x100])


def cheat_symbols():
    """Original-entry trampolines: the two 4-instruction blocks at the end of the cave."""
    words = [l.split() for l in open(os.path.join(HERE, 'ULES00476_arbitro.ini'))
             if l.startswith('_L 0x2')]
    mem = {(int(a, 16) & 0x0FFFFFFF) + 0x08800000: int(v, 16) for _, a, v in words}
    cave = sorted(a for a in mem if a >= 0x09E01000)
    return mem, cave, cave[-1] + 4 - 32, cave[-1] + 4 - 16


def raised(ref, ito):
    if ref == ito:
        return ref
    r = bytearray(ref)
    for o in OFFS:
        r[o] = max(r[o], 50)
    return bytes(r)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--port', type=int, required=True)
    ap.add_argument('--natural', type=int, default=40, help='natural resolver contacts to compare')
    a = ap.parse_args()
    c = None
    for _ in range(120):
        try:
            c = Client(a.port)
            break
        except Exception:
            time.sleep(0.5)
    assert c, 'no debugger'
    c.send('cpu.resume')

    class M:
        state_out = None
    if c.scene()[0] != 8:       # a state loaded with --state is already in the match
        assert drive.cmd_match(c, M) == 0, 'match not reached'
    g = Game(c)
    time.sleep(5)
    mem, cave, ticket_orig, resolver_orig = cheat_symbols()
    fails = []

    # 1. integrity: the cave is in memory as written and both entries jump into it
    live = g.rd(cave[0], cave[-1] + 4 - cave[0])
    bad = sum(struct.unpack_from('<I', live, x - cave[0])[0] != mem[x] for x in cave)
    for fn in (TICKET, RESOLVER):
        got, want = g.u32(fn), mem[fn]
        print('[cheat] entry %08X = %08X (expected %08X)' % (fn, got, want))
        if got != want:
            fails.append('hook %08X not applied' % fn)
    print('[cheat] cave words: %d, different: %d' % (len(cave), bad))
    if bad:
        fails.append('cave differs')
    assert not fails, fails

    # 2. ticket: forces x referees x ball touch x side
    g.wr(STOP, struct.pack('<II', 0x08000000 | (STOP >> 2 & 0x03FFFFFF), 0))
    g.bp(STOP)
    g.bp(FRAME)
    assert g.wait_stop(FRAME, 120), 'frame function never ran'
    g.bp(FRAME, False)
    base = g.snap()
    ref_now = g.rd(REF, 36)
    ito = g.rd(TABLE + 78 * 0x68 + 0x3E, 36)
    refs = [('partido', ref_now), ('ceros', bytes(36))]
    refs += [('tabla%d' % i, g.rd(TABLE + i * 0x68 + 0x3E, 36)) for i in (0, 9, 27, 45, 63, 78)]
    p1, p2 = PLAYERS + 0x240, PLAYERS + 0x480
    n = same = same_off = changed = restored = 0

    def run(fn, ref, force, touched, side, manual, mask):
        g.restore(base)
        g.wr(DATA, struct.pack('<I', mask))
        for addr, val in ((p1, 1), (p1 + 0x11, 1), (p1 + 0x12, side), (p2, 2), (p2 + 0x11, 2),
                          (p2 + 0x12, side ^ 1), (TOUCH, 1 if touched else 2), (0x090BAC44, 1),
                          (0x08A2FEFD, 0), (0x08A2F5D9, 0), (0x08A2F415, 0)):
            g.wr(addr, bytes([val]))
        for addr in (0x090BAC38, 0x090BAEB8, p1 + 0x14, p2 + 0x14):
            g.wr(addr, b'\0\0')
        g.wr(0x090BAC30, bytes(8))
        bias = base[0][BIAS - 0x090B0000]
        g.wr(REF, raised(ref, ito) if manual else ref)
        if manual:
            g.wr(BIAS, b'\0')
            if not touched:
                g.wr(p1 + 0x14, b'\2\0')
        v0 = g.guest_call(fn, (p1, p2, 1, force, 100, 0))
        out = (v0, g.rd(0x090BAC30, 8).hex())
        kept = manual or (g.rd(REF, 36) == ref and g.rd(BIAS, 1)[0] == bias
                          and g.rd(p1 + 0x14, 2) == b'\0\0')
        return out, kept

    for name, ref in refs:
        for force in (8, 20, 35, 41, 55, 70, 100, 118):
            for touched in (0, 1):
                for side in (0, 1):
                    k = (ref, force, touched, side)
                    hooked, kept = run(TICKET, *k, False, 0)
                    port, _ = run(ticket_orig, *k, True, 0)
                    off, _ = run(TICKET, *k, False, 7)
                    orig, _ = run(ticket_orig, *k, False, 0)
                    n += 1
                    same += hooked == port
                    same_off += off == orig
                    changed += hooked != orig
                    restored += kept
                    if hooked != port and len(fails) < 8:
                        fails.append('%s force=%d toco=%d side=%d: cheat %s port %s'
                                     % (name, force, touched, side, hooked, port))
                    if name == 'partido' and side == 0:
                        print('[tabla] fuerza=%3d toco=%d original=%d/%s cheat=%d/%s'
                              % (force, touched, orig[0], orig[1][2:4], hooked[0], hooked[1][2:4]))
        print('[ticket] %-8s %d cases, equal to port rules so far %d/%d' % (name, n, same, n), flush=True)
    print('[ticket] TOTAL %d: cheat==port %d, rules off==original %d, state restored %d, '
          'result differs from original %d' % (n, same, same_off, restored, changed))
    if not (same == same_off == restored == n):
        fails.append('ticket differential')

    # 3. resolver: contacts the match itself produces
    g.restore(base)
    g.wr(DATA, struct.pack('<IIII', 0, 0, 0, 0))
    seen = eq = kept = 0
    g.bp(RESOLVER)
    c.send('cpu.resume')
    end = time.time() + 900
    # no square/circle: in a replay they open "save replay" and the match stops (START leaves it)
    buttons = ('cross', 'up', 'cross', 'left', 'cross', 'down', 'cross', 'right')
    i = 0
    while seen < a.natural and time.time() < end:
        if not g.wait_stop(RESOLVER, 0.5):
            c.send('input.buttons.press', {'button': buttons[i % len(buttons)], 'duration': 30})
            i += 1
            continue
        g.bp(RESOLVER, False)
        r = g.regs()
        args = [r[x] for x in ARGS]
        out_ptr = args[0] if 0x08800000 <= args[0] < 0x0A000000 - 44 else None
        before, ref = g.snap(), g.rd(REF, 36)
        out0 = g.rd(out_ptr, 44) if out_ptr else b''
        res = []
        for fn, manual in ((RESOLVER, False), (resolver_orig, True)):
            g.restore(before)
            if out_ptr:
                g.wr(out_ptr, out0)
            if manual:
                g.wr(REF, raised(ref, ito))
            # same stack for both: zeroed, and the callee entered below the hook's 64-byte frame
            # (the function copies stack leftovers into its output)
            g.wr(r['sp'] - 0x800, bytes(0x800))
            v0 = g.guest_call(fn, args, v0=0, **({'sp': r['sp'] - 64} if manual else {}))
            if manual:
                g.wr(REF, ref)                      # what the port does on return
            else:
                kept += g.rd(REF, 36) == ref
            res.append((v0, g.snap(), g.rd(out_ptr, 44) if out_ptr else b''))
        g.restore(before)
        if out_ptr:
            g.wr(out_ptr, out0)
        if res[0] != res[1]:
            d = [base_a + i for (base_a, _), x, y in zip(REGIONS, res[0][1], res[1][1])
                 for i in range(len(x)) if x[i] != y[i]]
            print('[resolver] contact %d differs: v0 %08X/%08X, bytes %s, a0=%08X sp=%08X out %s / %s' %
                  (seen, res[0][0], res[1][0], ['%08X' % x for x in d[:12]], args[0], r['sp'],
                   res[0][2].hex(), res[1][2].hex()))
        seen += 1
        eq += res[0] == res[1]
        c.send('cpu.resume')
        time.sleep(0.2)
        g.bp(RESOLVER)
    g.bp(RESOLVER, False)
    print('[resolver] natural contacts %d: cheat==port %d, referee restored %d' % (seen, eq, kept))
    if seen == 0 or not (eq == kept == seen):
        fails.append('resolver differential')

    # 4. the match keeps running with the cheat on
    c.send('cpu.resume')
    g.wr(REF, ref_now)
    g.wr(DATA, struct.pack('<IIII', 0, 0, 0, 0))
    f0 = c.scene()
    end = time.time() + 240
    while time.time() < end:
        c.press(buttons[i % len(buttons)], 30)
        i += 1
        time.sleep(0.4)
    _, calls, tickets, resolver = struct.unpack('<IIII', g.rd(DATA, 16))
    f1 = c.scene()
    print('[partido] escena %s cuadro %s -> %s cuadro %s; ticket calls %d, fouls %d, resolver %d'
          % (f0[0], f0[1], f1[0], f1[1], calls, tickets, resolver))
    print('[partido] referee bytes unchanged: %s' % (g.rd(REF, 36) == ref_now))
    if f1[0] != 8 or f1[1] == f0[1]:
        fails.append('match stopped')
    for f in fails:
        print('[FAIL]', f)
    print('RESULT', 'FAIL' if fails else 'PASS')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
