# @category PES6
# Lista los sitios de llamada (referencias a la entrada) de una funcion, con la
# direccion de retorno y las instrucciones previas para revisar argumentos.
# Uso: -postScript CallSites.py <out_file> <func_addr> [instrucciones_previas]
import os

args = getScriptArgs()
out_path = args[0]
target = toAddr(args[1])
before = int(args[2]) if len(args) > 2 else 8
fn = getFunctionContaining(target)
if fn is not None:
    entry = fn.getEntryPoint()
else:
    entry = target

refs = []
for r in currentProgram.getReferenceManager().getReferencesTo(entry):
    refs.append(r)
refs.sort(key=lambda r: r.getFromAddress().getOffset())

with open(out_path, "w") as fh:
    fh.write("; call sites -> %s (func %s)\n" % (entry, fn.getName() if fn else "?"))
    for r in refs:
        frm = r.getFromAddress()
        ins = getInstructionAt(frm)
        caller = getFunctionContaining(frm)
        # MIPS: la direccion de retorno es la instruccion tras el delay slot,
        # no el propio delay slot (jal ocupa 2 palabras).
        if ins is not None:
            delay = getInstructionAt(frm.add(ins.getLength()))
            ret = delay.getAddress().add(delay.getLength()) if delay is not None else frm.add(ins.getLength())
        else:
            ret = frm
        fh.write("== call %s tipo %s caller %s (%s) ret %s\n" % (
            frm, r.getReferenceType(),
            caller.getEntryPoint() if caller else "?",
            caller.getName() if caller else "?", ret))
        lines = []
        cur = ins
        for _ in range(before + 2):
            if cur is None:
                break
            lines.append(cur)
            cur = cur.getPrevious()
        for i in reversed(lines):
            fh.write("   %08x  %s\n" % (i.getAddress().getOffset(), i.toString()))
        ret_ins = getInstructionAt(ret)
        if ret_ins is not None:
            fh.write("   ret %08x  %s\n" % (ret_ins.getAddress().getOffset(), ret_ins.toString()))
print("CallSites: %d referencias -> %s" % (len(refs), out_path))
