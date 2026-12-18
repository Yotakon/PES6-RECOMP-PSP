# @category PES6
# Busca comprobaciones de un campo de estructura: instruccion que accede a offset
# (p. ej. 0x42 en PES5 o 0x16 en PES6) y valores inmediatos en las instrucciones
# siguientes (ventana configurable). Usa el listing de Ghidra.
# Uso: -postScript FindFieldConst.py <out.tsv> <offset_hex> <ventana> <val1> [val2 ...]
import re
from ghidra.program.model.scalar import Scalar

args = getScriptArgs()
out_path = args[0]
field = int(args[1], 0)
window = int(args[2])
targets = set(int(x, 0) & 0xFFFFFFFF for x in args[3:])
pat = re.compile(r'(^|[^0-9a-fA-Fx])0x%x\(' % field)
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()

n = 0
with open(out_path, "w") as fh:
    fh.write("# func\tname\tfield_ins\tconst_ins\tvalue\n")
    it = listing.getInstructions(True)
    while it.hasNext():
        ins = it.next()
        txt = ins.toString()
        if not pat.search(txt):
            continue
        cur = ins
        found = {}
        for _ in range(window + 1):
            if cur is None:
                break
            for i in range(cur.getNumOperands()):
                for obj in cur.getOpObjects(i):
                    if isinstance(obj, Scalar):
                        v = obj.getUnsignedValue() & 0xFFFFFFFF
                        if v in targets and v not in found:
                            found[v] = cur
            cur = cur.getNext()
        if found:
            fn = fm.getFunctionContaining(ins.getAddress())
            for v, ci in found.items():
                fh.write("%08x\t%s\t%08x\t%08x\t0x%x\n" % (
                    fn.getEntryPoint().getOffset() if fn else 0,
                    fn.getName() if fn else "?",
                    ins.getAddress().getOffset(), ci.getAddress().getOffset(), v))
                n += 1
print("FindFieldConst: %d coincidencias -> %s" % (n, out_path))
