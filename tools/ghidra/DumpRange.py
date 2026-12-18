# @category PES6
# Vuelca el desensamblado de un rango [start, end] a un fichero.
# Si el rango no esta desensamblado, intenta crearlo con DisassembleCommand.
# Uso: -postScript DumpRange.py <out_file> <start> <end>
from ghidra.app.cmd.disassemble import DisassembleCommand
from ghidra.program.model.address import AddressSet

args = getScriptArgs()
out_path = args[0]
start = toAddr(args[1])
end = toAddr(args[2])

listing = currentProgram.getListing()
if listing.getInstructionAt(start) is None:
    cmd = DisassembleCommand(start, AddressSet(start, end), True)
    cmd.applyTo(currentProgram, monitor)

addr_set = AddressSet(start, end)
ins = listing.getInstructions(addr_set, True)
n = 0
with open(out_path, "w") as fh:
    fh.write("; rango %s..%s\n" % (start, end))
    while ins.hasNext():
        i = ins.next()
        fh.write("%08x  %s\n" % (i.getAddress().getOffset(), i.toString()))
        n += 1
print("DumpRange: %d instrucciones -> %s" % (n, out_path))
