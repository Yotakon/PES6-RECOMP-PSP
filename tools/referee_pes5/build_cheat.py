#!/usr/bin/env python3
"""Genera el CWCheat de PPSSPP (ULES00476_pes5.ini) para el arbitro PES5 en la ISO de PES 6 PSP.

Monta una cueva MIPS en 0x09E01000 (datos en 0x09E00000), compilada con psp-gcc desde
pes5ref.c, y parchea la entrada de foul_check (0x08FAEC18) con un salto. El modo se elige en
0x09E00000: 0 = decision original PES6 (0x08FAD8C0), 1 = decision PES5 portada (0x00BDED10).
El codigo lee contadores de prueba en 0x09E00000 (llamadas, ultimo codigo y cuenta 0..6).

Uso:
    python3 tools/referee_pes5/build_cheat.py [--gcc RUTA] [--out RUTA.ini] [--keep-build DIR]

Probado contra ULES00476.iso con PPSSPPHeadless b912959 (ver docs/60-gameplay-nativo.md).
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CAVE_BASE = 0x09E01000
DATA_BASE = 0x09E00000
CW_RAM_BASE = 0x20000000
PSP_RAM_BASE = 0x08800000
HOOK_ADDR = 0x08FAEC18


def cw_addr(psp_addr):
    return (CW_RAM_BASE + (psp_addr - PSP_RAM_BASE)) & 0xFFFFFFFF


def run(cmd, env):
    print('+', ' '.join(cmd))
    return subprocess.run(cmd, check=True, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--gcc', default=os.environ.get('PSP_GCC', os.path.expanduser('~/kbuild/pspdev/bin/psp-gcc')),
                    help='psp-gcc (por defecto ~/kbuild/pspdev/bin/psp-gcc)')
    ap.add_argument('--out', default=os.path.join(HERE, 'ULES00476_pes5.ini'),
                    help='INI CWCheat de salida')
    ap.add_argument('--keep-build', help='directorio donde dejar cave.elf/bin (si no, temporal)')
    a = ap.parse_args()

    gcc = os.path.abspath(os.path.expanduser(a.gcc))
    bindir = os.path.dirname(gcc)
    ld = os.path.join(bindir, 'psp-ld')
    objcopy = os.path.join(bindir, 'psp-objcopy')
    nm = os.path.join(bindir, 'psp-nm')
    for p in (gcc, ld, objcopy, nm):
        if not os.path.exists(p):
            sys.exit('falta %s' % p)
    env = dict(os.environ)
    env.pop('LD_PRELOAD', None)
    env.pop('LD_LIBRARY_PATH', None)
    tmp = None
    if a.keep_build:
        bdir = os.path.abspath(a.keep_build)
        os.makedirs(bdir, exist_ok=True)
    else:
        bdir = tmp = tempfile.mkdtemp(prefix='referee_pes5_')
    try:
        src = os.path.join(HERE, 'pes5ref.c')
        obj = os.path.join(bdir, 'pes5ref.o')
        elf = os.path.join(bdir, 'cave.elf')
        raw = os.path.join(bdir, 'cave.bin')
        run([gcc, '-Os', '-G0', '-fno-builtin', '-ffreestanding', '-march=allegrex',
             '-mabi=eabi', '-mno-abicalls', '-fno-pic', '-c', src, '-o', obj], env)
        run([ld, '-Ttext=0x%08X' % CAVE_BASE, '-e', 'foul_hook', obj, '-o', elf], env)
        run([objcopy, '-O', 'binary', '-j', '.text', elf, raw], env)
        syms = run([nm, elf], env)
        hook_addr = None
        for line in syms.splitlines():
            parts = line.split()
            if len(parts) >= 3 and parts[2] == 'foul_hook':
                hook_addr = int(parts[0], 16)
        if hook_addr is None:
            sys.exit('no se encontro el simbolo foul_hook')
        data = open(raw, 'rb').read()
        if len(data) % 4:
            sys.exit('cave.bin no es multiplo de 4')
        words = struct.unpack('<%dI' % (len(data) // 4), data)
        jop = 0x08000000 | ((hook_addr >> 2) & 0x03FFFFFF)
        lines = [
            '_S ULES-00476',
            '_G Pro Evolution Soccer 6',
            '_C1 Arbitro PES5 (prueba; modo en 0x09E00000: 0=PES6, 1=PES5)',
            '_L 0x%08X 0x%08X' % (cw_addr(HOOK_ADDR), jop),
        ]
        for i, w in enumerate(words):
            lines.append('_L 0x%08X 0x%08X' % (cw_addr(CAVE_BASE + 4 * i), w))
        with open(a.out, 'w', encoding='ascii') as f:
            f.write('\n'.join(lines) + '\n')
        print('foul_hook=0x%08X j=0x%08X cave=%d bytes (%d lineas _L) -> %s' %
              (hook_addr, jop, len(data), len(words) + 1, a.out))
        print('datos: 0x%08X (modo), +0x04 llamadas, +0x08 ultimo codigo, +0x0C..+0x24 cuentas 0..6' % DATA_BASE)
    finally:
        if tmp:
            shutil.rmtree(tmp, ignore_errors=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
