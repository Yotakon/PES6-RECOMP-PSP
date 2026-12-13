# @category PES6
# Find the pointer tables of a loaded image: runs of little-endian u32 words that point inside
# the image itself (a resource/asset table, a jump table of data...). Prints the start, the count
# and what the first entries point at, longest first.
#
# Usage (headless): -postScript FindPointerTables.py <min-entries> [image-base-hex]
# Example: build/ghidra_ps2_fant (ps2_fantasista_code.bin at 0xB20800)
from ghidra.program.model.address import AddressSet
import struct

args = getScriptArgs()
min_run = int(args[0]) if len(args) > 0 else 6
base_hex = args[1] if len(args) > 1 else None

mem = currentProgram.getMemory()
lo = currentProgram.getMinAddress().getOffset()
hi = currentProgram.getMaxAddress().getOffset()
if base_hex:
    lo = int(base_hex, 16)
    hi = lo + (hi - currentProgram.getMinAddress().getOffset())
size = min(hi - lo, 4 << 20)     # the loader may map a huge sparse block: only the image
buf = bytearray(size)
mem.getBytes(toAddr(lo), buf, 0, size)

words = struct.unpack_from("<%dI" % (size // 4), buf, 0)
runs = []
i = 0
n = len(words)
while i < n:
    v = words[i]
    if lo <= v < hi:
        j = i
        while j < n and lo <= words[j] < hi:
            j += 1
        if j - i >= min_run:
            runs.append((j - i, i, words[i:i + min(6, j - i)]))
        i = j
    else:
        i += 1

runs.sort(reverse=True)
print("pointer tables (>= %d) in 0x%X..0x%X: %d" % (min_run, lo, hi, len(runs)))
for count, at, first in runs[:20]:
    print("  %08X  %d entries  first: %s" % (lo + at * 4, count, " ".join("0x%X" % f for f in first)))
