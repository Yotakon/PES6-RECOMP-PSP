# Busca las instrucciones de conversion int->float del VU0 macro (vitof0/4/12/15, mnemonicos
# con "itof") y agrupa por funcion. Sirve para localizar el skinning: el juego convierte las
# posiciones s16 de los vertices con vitof12/vitof15 antes de aplicar las matrices.
# Uso: -postScript ScanItof.py [fichero_salida]
from collections import Counter

args = getScriptArgs()
out_path = args[0] if args else None

listing = currentProgram.getListing()
fm = currentProgram.getFunctionManager()
per_fn = Counter()
spots = []
it = listing.getInstructions(True)
while it.hasNext():
    ins = it.next()
    m = ins.getMnemonicString().lower()
    if "itof" in m:
        a = ins.getAddress()
        fn = fm.getFunctionContaining(a)
        name = fn.getName() if fn else "?"
        ep = fn.getEntryPoint().toString() if fn else "?"
        per_fn[(ep, name)] += 1
        spots.append((a.toString(), m, ep))

print("instrucciones itof: %d" % len(spots))
for (ep, name), n in per_fn.most_common(25):
    print("  %4d  %s  %s" % (n, ep, name))
if out_path:
    with open(out_path, "w") as f:
        for a, m, ep in spots:
            f.write("%s  %s  (fn %s)\n" % (a, m, ep))
    print("detalle en", out_path)
