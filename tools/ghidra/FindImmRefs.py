# @category PES6
# Busca instrucciones con un operando escalar (inmediato) igual a uno de los valores dados.
# Uso: -postScript FindImmRefs.py <out.tsv> <valor1> [valor2 ...]
# Salida TSV: funcion_entrada  funcion_nombre  instruccion  texto  valor
from ghidra.program.model.scalar import Scalar

args = getScriptArgs()
out_path = args[0]
targets = set(int(x, 0) & 0xFFFFFFFF for x in args[1:])
fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()

n = 0
with open(out_path, "w") as fh:
    fh.write("# func\tname\tins\ttext\tvalue\n")
    it = listing.getInstructions(True)
    while it.hasNext():
        ins = it.next()
        vals = []
        for i in range(ins.getNumOperands()):
            for obj in ins.getOpObjects(i):
                if isinstance(obj, Scalar):
                    v = obj.getUnsignedValue() & 0xFFFFFFFF
                    if v in targets:
                        vals.append(v)
        if not vals:
            continue
        fn = fm.getFunctionContaining(ins.getAddress())
        for v in vals:
            fh.write("%08x\t%s\t%08x\t%s\t0x%x\n" % (
                fn.getEntryPoint().getOffset() if fn else 0,
                fn.getName() if fn else "?",
                ins.getAddress().getOffset(), ins.toString(), v))
            n += 1
print("FindImmRefs: %d coincidencias -> %s" % (n, out_path))
