#!/usr/bin/env python3
"""spv2c.py <in.spv>... <out.h>: SPIR-V binaries as C arrays, named after their files
(ge.vert.spv -> ge_vert_spv), in ge_vk_spv.h."""
import os, struct, sys
def arr(path):
    name = os.path.basename(path).replace(".", "_")
    d = open(path, "rb").read()
    w = struct.unpack("<%dI" % (len(d) // 4), d)
    body = ",".join("0x%08x" % x for x in w)
    return "static const uint32_t %s[%d] = {%s};\n" % (name, len(w), body)
open(sys.argv[-1], "w").write("#include <stdint.h>\n" + "".join(arr(p) for p in sys.argv[1:-1]))
