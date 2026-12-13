# Lista las referencias (call/jump/fallthrough) a una direccion.
# Uso: -postScript Xrefs.py 0x0882331c
args = getScriptArgs()
addr = toAddr(args[0])
refs = currentProgram.getReferenceManager().getReferencesTo(addr)
n = 0
for r in refs:
    frm = r.getFromAddress()
    fn = getFunctionContaining(frm)
    print("%s  %s  %s  (fn %s %s)" % (frm, r.getReferenceType(), r.getToAddress(),
                                      fn.getEntryPoint() if fn else "?", fn.getName() if fn else "?"))
    n += 1
print("referencias: %d" % n)
