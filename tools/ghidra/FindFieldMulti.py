# @category PES6
# Busca funciones que acceden a un offset de memoria (p. ej. 0x42/0x16) y contienen
# muchos escalares distintos en 1..max_val (candidatas a dispatcher de estados).
# Uso: -postScript FindFieldMulti.py <out.tsv> <field_hex> <max_val_hex> <min_distinct>
import re
from ghidra.program.model.scalar import Scalar

args = getScriptArgs()
out_path = args[0]
field = int(args[1], 0)
maxv = int(args[2], 0)
minc = int(args[3], 0)
pat = re.compile(r'0x%x\(' % field)
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()

with open(out_path, "w") as fh:
    fh.write("# func\tname\tsize\tnvals\tvalues\tfield_example\n")
    for f in fm.getFunctions(True):
        has_field = False
        field_ex = ""
        vals = {}
        it = listing.getInstructions(f.getBody(), True)
        while it.hasNext():
            ins = it.next()
            txt = ins.toString()
            if not has_field and pat.search(txt):
                has_field = True
                field_ex = "%08x:%s" % (ins.getAddress().getOffset(), txt)
            for i in range(ins.getNumOperands()):
                for obj in ins.getOpObjects(i):
                    if isinstance(obj, Scalar):
                        v = obj.getUnsignedValue()
                        if 1 <= v <= maxv and v not in vals:
                            vals[v] = "%08x:%s" % (ins.getAddress().getOffset(), txt)
        if has_field and len(vals) >= minc:
            fh.write("%08x\t%s\t%d\t%d\t%s\t%s\n" % (
                f.getEntryPoint().getOffset(), f.getName(), f.getBody().getNumAddresses(),
                len(vals), ",".join("0x%x" % v for v in sorted(vals)), field_ex))
print("FindFieldMulti: -> %s" % out_path)
