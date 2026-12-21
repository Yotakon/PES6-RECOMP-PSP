#!/usr/bin/env python3
"""Build ULES00476_arbitro.ini (CWCheat) from referee.s with clang and ld.lld.

The cave is written to 0x09E01000 on every cheat pass. Each game function is patched only while
game.ovl is the overlay in memory: its prologue and one later word must be the original ones."""
import os, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CAVE, BASE = 0x09E01000, 0x08800000
OVL_BASE = 0x08D4E880
TICKET, RESOLVER = 0x08FAEC80, 0x08FB0B70


def build(ovl_path, out):
    ovl = open(ovl_path, 'rb').read()
    word = lambda a: struct.unpack_from('<I', ovl, a - OVL_BASE)[0]
    with tempfile.TemporaryDirectory() as t:
        o, elf, raw = (os.path.join(t, n) for n in ('r.o', 'r.elf', 'r.bin'))
        subprocess.run(['clang', '-target', 'mipsel-none-elf', '-march=mips32', '-mno-abicalls',
                        '-fno-pic', '-c', os.path.join(HERE, 'referee.s'), '-o', o], check=True)
        subprocess.run(['ld.lld', '-Ttext=0x%X' % CAVE, '-e', 'ticket_hook', o, '-o', elf], check=True)
        subprocess.run(['llvm-objcopy', '-O', 'binary', '-j', '.text', elf, raw], check=True)
        code = open(raw, 'rb').read()
        syms = {p[-1]: int(p[0], 16) for p in (l.split() for l in subprocess.run(
            ['llvm-nm', elf], check=True, capture_output=True, text=True).stdout.splitlines()) if len(p) == 3}
    lines = ['_S ULES-00476', '_G Pro Evolution Soccer 6', '_C1 Arbitro PES6 estricto e imparcial']
    for i in range(0, len(code), 4):
        lines.append('_L 0x%08X 0x%08X' % (0x20000000 | (CAVE + i - BASE),
                                            struct.unpack_from('<I', code, i)[0]))
    for func, hook in ((TICKET, syms['ticket_hook']), (RESOLVER, syms['resolver_hook'])):
        # the first jal of the function tells game.ovl apart from any other overlay at this address
        mark = next(a for a in range(func + 8, func + 0x400, 4) if word(a) >> 26 == 3)
        conds = [(a, half) for a in (func, mark) for half in (0, 2)]
        body = ['_L 0x%08X 0x%08X' % (0x20000000 | (func - BASE), 0x08000000 | (hook >> 2 & 0x03FFFFFF)),
                '_L 0x%08X 0x00000000' % (0x20000000 | (func + 4 - BASE))]
        for n, (a, half) in enumerate(conds):
            skip = len(conds) - 1 - n + len(body)
            value = word(a) >> (8 * half) & 0xFFFF
            lines.append('_L 0x%08X 0x%08X' % (0xE0000000 | skip << 16 | value, a + half - BASE))
        lines += body
    open(out, 'w', newline='\n').write('\n'.join(lines) + '\n')
    print('cave %d bytes, ticket_hook %08X, resolver_hook %08X -> %s'
          % (len(code), syms['ticket_hook'], syms['resolver_hook'], out))


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: build_cheat.py <game.ovl from over.afs>')
    build(sys.argv[1], os.path.join(HERE, 'ULES00476_arbitro.ini'))
