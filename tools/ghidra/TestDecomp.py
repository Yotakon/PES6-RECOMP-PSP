# Test del descompilador nativo: descompila la entrada del programa actual (Jython, Python 2).
from ghidra.app.decompiler import DecompInterface
from ghidra.util.task import ConsoleTaskMonitor
f = currentProgram.getFunctionManager().getFunctions(True).next()
di = DecompInterface()
di.openProgram(currentProgram)
res = di.decompileFunction(f, 60, ConsoleTaskMonitor())
c = res.getDecompiledFunction().getC()
print("DECOMP OK: " + c[:400].replace("\n", " | "))
