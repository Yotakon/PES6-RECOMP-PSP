# Busca una funcion por nombre y lista quien la llama, con las instrucciones previas
# (para leer los argumentos, p.ej. el tbw de sceGuTexImage).
# @category PES6
# @runtime Jython
from ghidra.program.model.symbol import RefType

name = getScriptArgs()[0] if len(getScriptArgs()) > 0 else "sceGuTexImage"
before = int(getScriptArgs()[1]) if len(getScriptArgs()) > 1 else 8

st = currentProgram.getSymbolTable()
fns = [s for s in st.getAllSymbols(True) if s.getName() == name]
print("simbolos %s: %d" % (name, len(fns)))
for s in fns[:3]:
    f = getFunctionAt(s.getAddress())
    print("  %s en %s (funcion %s)" % (s.getName(), s.getAddress(), f))
    if f is None:
        continue
    refs = getReferencesTo(f.getEntryPoint())
    print("  referencias: %d" % len(refs))
    for r in refs[:40]:
        a = r.getFromAddress()
        print("   desde %s tipo %s" % (a, r.getReferenceType()))
        ins = getInstructionAt(a)
        cur = ins
        lines = []
        for i in range(before + 1):
            if cur is None:
                break
            lines.append("%s  %s" % (cur.getAddress(), cur))
            cur = cur.getPrevious()
        for ln in reversed(lines):
            print("      " + ln)
