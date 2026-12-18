# @category PES6
# Vuelca contexto de instrucciones para una lista de direcciones (una por linea, hex).
# Uso: -postScript DumpList.py <in_addrs> <out_file> [antes] [despues]
import os

args = getScriptArgs()
in_path = args[0]
out_path = args[1]
before = int(args[2]) if len(args) > 2 else 4
after = int(args[3]) if len(args) > 3 else 4
listing = currentProgram.getListing()
fm = currentProgram.getFunctionManager()

with open(in_path) as fi, open(out_path, "w") as fo:
    for line in fi:
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        a = toAddr(int(line, 16))
        ins = listing.getInstructionAt(a)
        if ins is None:
            fo.write("== %s: sin instruccion\n" % line)
            continue
        fn = fm.getFunctionContaining(a)
        fo.write("== %s (func %s %s)\n" % (
            line, fn.getEntryPoint() if fn else "?", fn.getName() if fn else "?"))
        lines = []
        cur = ins
        for _ in range(before + 1):
            if cur is None:
                break
            lines.append(cur)
            cur = cur.getPrevious()
        cur = ins.getNext()
        for _ in range(after):
            if cur is None:
                break
            lines.append(cur)
            cur = cur.getNext()
        for i in lines:
            fo.write("   %08x  %-12s %s\n" % (i.getAddress().getOffset(),
                                                i.getMnemonicString(), i.toString()))
print("DumpList: %s -> %s" % (in_path, out_path))
