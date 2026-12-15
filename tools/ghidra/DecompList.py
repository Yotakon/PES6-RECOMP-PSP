# @category PES6
from ghidra.app.decompiler import DecompInterface
from ghidra.util.task import ConsoleTaskMonitor
args = getScriptArgs()
addrs = [l.split()[0] for l in open(args[0]) if l.strip()]
iface = DecompInterface(); iface.openProgram(currentProgram)
out = open(args[1], "w")
for a in addrs:
    f = getFunctionAt(toAddr(a)) or getFunctionContaining(toAddr(a))
    if f is None:
        out.write("// no function at %s\n" % a); continue
    r = iface.decompileFunction(f, 120, ConsoleTaskMonitor())
    out.write("// ===== %s =====\n" % f.getEntryPoint())
    out.write(r.getDecompiledFunction().getC() if r.decompileCompleted() else "// failed\n")
out.close()
