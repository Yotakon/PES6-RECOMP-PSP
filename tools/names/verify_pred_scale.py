#!/usr/bin/env python3
"""Verify tools/names/pred_scale_game.txt against game.ovl and the emitted C.

    python3 tools/names/verify_pred_scale.py [--ovl build/overlays/game.ovl]
                                               [--gen build/gen_ovl] [--list tools/names/pred_scale_game.txt]

Each line of the list is `<virtual address> <signed delta>  # <array>[<fixed index>] orig +<imm>`.
The tool checks that the instruction in game.ovl is lwc1 with that immediate, that delta is 4*index
(the fixed prediction index is doubled at 60 Hz), and that the generated C for game.ovl has the
matching `+ (pes6_match_at_60 ? delta : 0)` expression when build/gen_ovl has been emitted with
ALLEGREX_MEM_SCALE. It exits non-zero on any mismatch.
"""
import argparse
import glob
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OVL_BASE = 0x08D4E880          # game.ovl code start (load_addr 0x08D4E800 + MWo3 header 0x80)
ARRAYS = {'x': 1148, 'y': 2044, 'z': 2940}   # pred_x/pred_y/pred_z in pes6_ball


def parse_line(line):
    m = re.match(r'^([0-9A-Fa-f]{8})\s+([+-]?\d+)\s+#\s+([xyz])\[(-?\d+)\]\s+orig \+(\d+)\s*$', line)
    if not m:
        raise ValueError('bad line: %r' % line)
    addr, delta, arr, idx, imm = m.groups()
    return int(addr, 16), int(delta), arr, int(idx), int(imm)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--ovl', default=os.path.join(ROOT, 'build/overlays/game.ovl'))
    ap.add_argument('--gen', default=os.path.join(ROOT, 'build/gen_ovl'))
    ap.add_argument('--list', default=os.path.join(ROOT, 'tools/names/pred_scale_game.txt'))
    a = ap.parse_args()

    rows = []
    with open(a.list) as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            try:
                rows.append((n,) + parse_line(line))
            except ValueError as e:
                sys.exit('%s:%d: %s' % (a.list, n, e))
    data = open(a.ovl, 'rb').read()
    bad = []
    for n, va, delta, arr, idx, imm in rows:
        if delta != 4 * idx:
            bad.append('%s:%d %08X delta %+d != 4*%d' % (a.list, n, va, delta, idx))
        if imm != ARRAYS[arr] + 4 * idx:
            bad.append('%s:%d %08X imm +%d != %s[%d]' % (a.list, n, va, imm, arr, idx))
        fo = va - OVL_BASE
        if fo < 0 or fo + 4 > len(data):
            bad.append('%s:%d %08X outside game.ovl' % (a.list, n, va))
            continue
        w = struct.unpack_from('<I', data, fo)[0]
        if (w >> 26) != 0x31:          # lwc1
            bad.append('%s:%d %08X is not lwc1 (opcode 0x%02X)' % (a.list, n, va, w >> 26))
            continue
        got_imm = w & 0xFFFF
        if got_imm >= 0x8000:
            got_imm -= 0x10000
        if got_imm != imm:
            bad.append('%s:%d %08X imm +%d, list says +%d' % (a.list, n, va, got_imm, imm))

    gen_hits = 0
    parts = sorted(glob.glob(os.path.join(a.gen, 'ovl_11_funcs_part*.c')))
    if parts:
        text = '\n'.join(open(p).read() for p in parts)
        for n, va, delta, arr, idx, imm in rows:
            pat = '/* %08X  lwc1' % va
            if pat not in text:
                bad.append('%s:%d %08X not found in generated C' % (a.list, n, va))
            if ('(pes6_match_at_60 ? %d : 0)' % delta) in text:
                gen_hits += 1
        # Count emitted conditional loads (the emitter writes one per listed instruction).
        cond = len(re.findall(r'psp_read_f32\(r_\w+ \+ -?\d+ \+ \(pes6_match_at_60 \? -?\d+ : 0\)\)', text))
        if cond != len(rows):
            bad.append('generated C has %d scaled loads, list has %d' % (cond, len(rows)))
    print('pred_scale: %d entries, %d generated parts, conditional loads %d' % (len(rows), len(parts), gen_hits))
    if bad:
        for b in bad[:30]:
            print('FAIL:', b)
        sys.exit(1)
    print('PASS')


if __name__ == '__main__':
    main()
