#!/usr/bin/env python3
"""ppdmp2bin.py <volcado.ppdmp> <out.bin>: descomprime un volcado GE de PPSSPP para ge_replay."""
import ctypes, struct, sys, collections
z=ctypes.CDLL('libzstd.so.1'); z.ZSTD_decompress.restype=ctypes.c_size_t
def dec(src,n):
    out=ctypes.create_string_buffer(n)
    r=z.ZSTD_decompress(out,ctypes.c_size_t(n),src,ctypes.c_size_t(len(src)))
    assert r==n,(r,n); return out.raw
d=open(sys.argv[1],'rb').read()
magic,ver=struct.unpack_from('<8sI',d,0); o=24
nc,nb=struct.unpack_from('<II',d,o); o+=8
c,=struct.unpack_from('<I',d,o); o+=4; cmds=dec(d[o:o+c],nc*9); o+=c
c,=struct.unpack_from('<I',d,o); o+=4; buf=dec(d[o:o+c],nb); o+=c
assert o==len(d),(o,len(d))
open(sys.argv[2],'wb').write(struct.pack('<II',nc,nb)+cmds+buf)
h=collections.Counter(cmds[i*9] for i in range(nc))
print(magic,ver,nc,nb,{hex(k):v for k,v in sorted(h.items())})
