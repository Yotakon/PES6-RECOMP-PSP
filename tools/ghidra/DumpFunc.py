# Vuelca el desensamblado de una funcion (o rango) a un fichero.
# Uso: -postScript DumpFunc.py <direccion> <fichero> [max_instrucciones]
from ghidra.program.model.address import AddressSet

args = getScriptArgs()
addr = toAddr(args[0])
out_path = args[1]
limit = int(args[2]) if len(args) > 2 else 2000

fn = getFunctionContaining(addr)
if fn is None:
    print("sin funcion en %s" % args[0])
else:
    listing = currentProgram.getListing()
    ins = listing.getInstructions(fn.getBody(), True)
    n = 0
    with open(out_path, "w") as f:
        f.write("; %s %s\n" % (fn.getName(), fn.getEntryPoint()))
        while ins.hasNext() and n < limit:
            i = ins.next()
            f.write("%08x  %s\n" % (i.getAddress().getOffset(), i.toString()))
            n += 1
    print("%s: %d instrucciones" % (out_path, n))
