# Lista las referencias (call/jump/lectura/escritura) a una o varias direcciones.
# Uso: -postScript Xrefs.py 0x0882331c [0x090bac30 ...]
args = getScriptArgs()
if not args:
    print("Uso: Xrefs.py <direccion> [direccion ...]")
else:
    for arg in args:
        addr = toAddr(arg)
        refs = list(currentProgram.getReferenceManager().getReferencesTo(addr))
        print("== %s (%d)" % (addr, len(refs)))
        for r in refs:
            frm = r.getFromAddress()
            fn = getFunctionContaining(frm)
            print("%s  %s  %s  (fn %s %s)" % (frm, r.getReferenceType(), r.getToAddress(),
                                              fn.getEntryPoint() if fn else "?", fn.getName() if fn else "?"))
