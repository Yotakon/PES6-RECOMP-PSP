# @category PES6
from ghidra.app.decompiler import DecompInterface
from ghidra.util.task import ConsoleTaskMonitor
addrs=[l.strip() for l in open(getScriptArgs()[0]) if l.strip()]
iface=DecompInterface(); iface.openProgram(currentProgram)
out=open(getScriptArgs()[1],"w")
for a in addrs:
    ad=toAddr(a); disassemble(ad)
    f=getFunctionAt(ad) or createFunction(ad,None)
    if f is None: out.write("// fail %s\n"%a); continue
    r=iface.decompileFunction(f,120,ConsoleTaskMonitor())
    out.write("// ===== %s =====\n"%a)
    out.write(r.getDecompiledFunction().getC() if r.decompileCompleted() else "// failed\n")
out.close()
