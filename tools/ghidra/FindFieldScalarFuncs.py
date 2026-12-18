# @category PES6
# Lista funciones que acceden a un offset de memoria (p. ej. 0x42/0x16/0x30) y
# contienen ademas algun operando escalar de los valores dados en cualquier punto
# de la funcion. Util para descartar usos de IDs en un dispatcher grande.
# Uso: -postScript FindFieldScalarFuncs.py <out.tsv> <offset_hex> <val1> [val2 ...]
import re
from ghidra.program.model.scalar import Scalar

args = getScriptArgs()
out_path = args[0]
field = int(args[1], 0)
targets = set(int(x, 0) & 0xFFFFFFFF for x in args[2:])
pat = re.compile(r'0x%x\(' % field)
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()

n = 0
with open(out_path, "w") as fh:
    fh.write("# func\tname\tsize\tfield_ins\tscalars\n")
    for f in fm.getFunctions(True):
        has_field = False
        field_ins = []
        scalars = {}
        it = listing.getInstructions(f.getBody(), True)
        while it.hasNext():
            ins = it.next()
            txt = ins.toString()
            if pat.search(txt):
                has_field = True
                if len(field_ins) < 8:
                    field_ins.append("%08x:%s" % (ins.getAddress().getOffset(), txt))
            for i in range(ins.getNumOperands()):
                for obj in ins.getOpObjects(i):
                    if isinstance(obj, Scalar):
                        v = obj.getUnsignedValue() & 0xFFFFFFFF
                        if v in targets:
                            scalars[v] = "%08x:%s" % (ins.getAddress().getOffset(), txt)
                            break
        if has_field and scalars:
            fh.write("%08x\t%s\t%d\t%s\t%s\n" % (
                f.getEntryPoint().getOffset(), f.getName(), f.getBody().getNumAddresses(),
                " | ".join(field_ins), " | ".join(
                    "0x%x@%s" % (v, scalars[v]) for v in sorted(scalars))))
            n += 1
print("FindFieldScalarFuncs: %d funciones -> %s" % (n, out_path))
