# @category PES6
# Busca comparaciones/cargas del campo de accion (+0x42 PES5 o +0x16 PES6) con
# constantes concretas: detecta `lbu reg,off(base)` y busca en las instrucciones
# siguientes un `li temp,VAL` + rama que use `reg` y `temp`.
# Uso: -postScript FindActionCompare.py <out.tsv> <off_hex> <val1> [val2 ...]
import re
from ghidra.program.model.scalar import Scalar

args = getScriptArgs()
out_path = args[0]
field = int(args[1], 0)
targets = set(int(x, 0) & 0xFFFFFFFF for x in args[2:])
load_re = re.compile(r'^(lbu|lb)\s+([a-z0-9]+),\s*0x%x\(' % field)
branch_re = re.compile(r'^(beq|bne|beql|bnel)\s+([a-z0-9]+),\s*([a-z0-9]+)')
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()

n = 0
with open(out_path, "w") as fh:
    fh.write("# func\tload_ins\treg\tcompare_ins\tvalue\tbranch_ins\n")
    it = listing.getInstructions(True)
    while it.hasNext():
        ins = it.next()
        txt = ins.toString().strip()
        m = load_re.match(txt)
        if not m:
            continue
        reg = m.group(2)
        consts = {}
        cur = ins.getNext()
        steps = 0
        while cur is not None and steps < 16:
            ct = cur.toString().strip()
            if cur is not ins:
                # registrar li/addiu con escalar destino
                mm = re.match(r'^(li|addiu|ori)\s+([a-z0-9]+),\s*(?:zero,\s*)?(-?0x[0-9a-fA-F]+|\d+)$', ct)
                if mm:
                    try:
                        v = int(mm.group(3), 0) & 0xFFFFFFFF
                        if v in targets:
                            consts[mm.group(2)] = (v, cur)
                    except Exception:
                        pass
                bm = branch_re.match(ct)
                if bm and reg in (bm.group(2), bm.group(3)):
                    other = bm.group(3) if bm.group(2) == reg else bm.group(2)
                    if other in consts:
                        v, ci = consts[other]
                        fn = fm.getFunctionContaining(ins.getAddress())
                        fh.write("%08x\t%08x\t%s\t%08x\t0x%x\t%08x\t%s\n" % (
                            fn.getEntryPoint().getOffset() if fn else 0,
                            ins.getAddress().getOffset(), reg,
                            ci.getAddress().getOffset(), v,
                            cur.getAddress().getOffset(), ct))
                        n += 1
            cur = cur.getNext()
            steps += 1
print("FindActionCompare: %d comparaciones -> %s" % (n, out_path))
