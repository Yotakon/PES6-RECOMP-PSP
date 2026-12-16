# @category PES6
# -*- coding: utf-8 -*-
# Decompile every function of this program into one C file per function, plus an
# index, so the whole game can be read and searched offline (docs/20 §6).
# Usage: -postScript ExportDecomp.py <outdir> [max_body_bytes] [timeout_s]
# Out: <outdir>/<ADDR>_<name>.c and <outdir>/index.tsv (addr, bytes, name, ok)
# Derived from the game's code: it lives under build/ (git-ignored), never in git.
import os
from ghidra.app.decompiler import DecompInterface, DecompileOptions
from ghidra.util.task import ConsoleTaskMonitor

args = getScriptArgs()
outdir = args[0]
max_body = int(args[1]) if len(args) > 1 else 0
timeout = int(args[2]) if len(args) > 2 else 60
if not os.path.isdir(outdir):
    os.makedirs(outdir)
for old in os.listdir(outdir):
    if old.endswith('.c'):
        os.remove(os.path.join(outdir, old))

iface = DecompInterface()
iface.setOptions(DecompileOptions())
iface.openProgram(currentProgram)
mon = ConsoleTaskMonitor()
ok = bad = 0
with open(os.path.join(outdir, 'index.tsv'), 'w') as idx:
    for f in currentProgram.getFunctionManager().getFunctions(True):
        a = '%08X' % f.getEntryPoint().getOffset()
        if max_body and f.getBody().getNumAddresses() > max_body:
            idx.write('%s\t%d\t%s\t-1\n' % (a, f.getBody().getNumAddresses(), f.getName()))
            continue
        res = iface.decompileFunction(f, timeout, mon)
        good = res.decompileCompleted()
        if good:
            with open(os.path.join(outdir, '%s_%s.c' % (a, f.getName())), 'w') as fh:
                fh.write(res.getDecompiledFunction().getC())
            ok += 1
        else:
            bad += 1
        idx.write('%s\t%d\t%s\t%d\n' % (a, f.getBody().getNumAddresses(), f.getName(), good))
print('ExportDecomp: %d decompiled, %d failed -> %s' % (ok, bad, outdir))
