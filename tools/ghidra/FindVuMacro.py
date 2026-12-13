# Busca en el programa actual las funciones con mas instrucciones COP2 del VU0 en modo
# macro (vmmul, vmulax, vadd, vlqc...) y las imprime ordenadas. Sirve para localizar el
# skinning del juego de PS2 sin emulador.
# Uso: analyzeHeadless ... -postScript FindVuMacro.py [minimo]
from ghidra.program.model.listing import Function

args = getScriptArgs()
minimum = int(args[0]) if args else 8

fm = currentProgram.getFunctionManager()
listing = currentProgram.getListing()
rows = []
it = fm.getFunctions(True)
while it.hasNext():
    fn = it.next()
    n = 0
    body = fn.getBody()
    ins = listing.getInstructions(body, True)
    while ins.hasNext():
        i = ins.next()
        m = i.getMnemonicString().lower()
        if m.startswith("v") or m.startswith("qm"):
            n += 1
    if n >= minimum:
        rows.append((n, fn.getEntryPoint().toString(), fn.getName()))
rows.sort(reverse=True)
print("Funciones con COP2 macro: %d" % len(rows))
for n, ep, name in rows[:40]:
    print("  %4d  %s  %s" % (n, ep, name))
