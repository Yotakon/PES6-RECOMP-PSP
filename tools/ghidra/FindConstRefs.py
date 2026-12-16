# @category PES6
# -*- coding: utf-8 -*-
# Busca constantes de 32 bits (p. ej. bits IEEE-754 de floats) en la memoria del
# programa y lista las funciones que las referencian.
# Uso headless: -postScript FindConstRefs.py <out.tsv> <0xVALOR> [0xVALOR ...]
# Salida: <funcion>\t<direccion_dato>\t<valor>
import struct
from ghidra.program.model.address import AddressSet

args = getScriptArgs()
out_path = args[0]
vals = [int(x, 0) & 0xFFFFFFFF for x in args[1:]]

mem = currentProgram.getMemory()
refs = currentProgram.getReferenceManager()
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()
found = []  # (valor, addr)
for v in vals:
    pat = struct.pack("<I", v)
    for block in mem.getBlocks():
        if not block.isInitialized() or not block.isLoaded():
            continue
        addr = block.getStart()
        end = block.getEnd()
        while addr <= end:
            nxt = mem.findBytes(addr, end, pat, None, True, monitor)
            if nxt is None:
                break
            found.append((v, nxt))
            addr = nxt.add(1)
            if monitor.isCancelled():
                break

with open(out_path, "w") as fh:
    fh.write("# valor\tdato\tfuncion\n")
    for v, a in found:
        rs = refs.getReferencesTo(a)
        if not rs:
            continue
        seen = set()
        for r in rs:
            frm = r.getFromAddress()
            fn = fm.getFunctionContaining(frm)
            if fn is None:
                continue
            key = (fn.getEntryPoint().getOffset(), frm.getOffset())
            if key in seen:
                continue
            seen.add(key)
            fh.write("0x%08X\t%08X\t%s\t%08X\t%s\n" % (
                v, a.getOffset(), fn.getName(), frm.getOffset(), listing.getInstructionAt(frm)))
print("FindConstRefs: %d datos, %d entradas -> %s" % (len(found), 0, out_path))
