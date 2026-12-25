#!/usr/bin/env python3
"""spv2c.py <ge.vert.spv> <ge.frag.spv> <ov.vert.spv> <ov.frag.spv> <cloth.comp.spv> <out.h>: SPIR-V binaries as C arrays (glslc output -> ge_vk_spv.h)."""
import struct, sys
def arr(name, path):
    d = open(path, "rb").read()
    w = struct.unpack("<%dI" % (len(d) // 4), d)
    body = ",".join("0x%08x" % x for x in w)
    return "static const uint32_t %s[%d] = {%s};\n" % (name, len(w), body)
open(sys.argv[6], "w").write("#include <stdint.h>\n" + arr("ge_vert_spv", sys.argv[1]) + arr("ge_frag_spv", sys.argv[2]) +
                              arr("ov_vert_spv", sys.argv[3]) + arr("ov_frag_spv", sys.argv[4]) + arr("cloth_comp_spv", sys.argv[5]))
