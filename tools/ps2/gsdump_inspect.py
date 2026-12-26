#!/usr/bin/env python3
"""Inspecciona un GS dump de PES 6 PS2 (PCSX2/ARMSX2) y resume sus draws.

Uso:
  gsdump_inspect.py info  DUMP.gs|DUMP.gs.zst
  gsdump_inspect.py draws DUMP.gs|DUMP.gs.zst [--frame N] [--tbp HEX] [--min-verts N]
  gsdump_inspect.py tex   DUMP.gs|DUMP.gs.zst --tbp HEX --out TEX.png
                          [--cbp HEX] [--psm 19|20] [--width W] [--height H] [--csm 0|1] [--csa N]

Lee el formato moderno de GS dump (magic 0xFFFFFFFF) con estado congelado, bloque de
registros privilegiados y paquetes GIF, y decodifica los registros GS de cada raiz de
vertices: PRIM, TEX0/TEX1, CLAMP, TEST, ALPHA, FRAME, ZBUF, XYOFFSET, color, ST/UV y
coordenadas. Sirve para contrastar el render nativo P6M2 con lo que hace la PS2
(filtrado, alpha test, mezcla, z-test, TBP/CLUT de la textura).

Opciones:
  info            cabecera, serial, resolucion y numero de frames/paquetes.
  draws           lista de grupos de vertices (un draw por estado GS); por defecto todos.
  --frame N       frame a inspeccionar (0 = primero; por defecto 0).
  --tbp HEX       filtra por TEX0.TBP0 (direccion VRAM en bloques de 256 B).
  --min-verts N   oculta grupos con menos de N vertices (por defecto 2).
  --all           no filtra grupos (equivale a --min-verts 1).
"""
import argparse
import collections
import struct
import subprocess
import sys
import zlib

ADDR_NAMES = {
    0x00: 'PRIM', 0x01: 'RGBAQ', 0x02: 'ST', 0x03: 'UV', 0x04: 'XYZF2', 0x05: 'XYZ2',
    0x06: 'TEX0_1', 0x07: 'TEX0_2', 0x08: 'CLAMP_1', 0x09: 'CLAMP_2', 0x0a: 'FOG',
    0x0c: 'XYZF3', 0x0d: 'XYZ3', 0x0f: 'NOP', 0x14: 'TEX1_1', 0x15: 'TEX1_2',
    0x16: 'TEX2_1', 0x17: 'TEX2_2', 0x18: 'XYOFFSET_1', 0x19: 'XYOFFSET_2',
    0x1a: 'PRMODECONT', 0x1b: 'PRMODE', 0x1c: 'TEXCLUT', 0x22: 'SCANMSK',
    0x34: 'MIPTBP1_1', 0x35: 'MIPTBP1_2', 0x36: 'MIPTBP2_1', 0x37: 'MIPTBP2_2',
    0x3b: 'TEXA', 0x3d: 'FOGCOL', 0x3f: 'TEXFLUSH', 0x40: 'SCISSOR_1', 0x41: 'SCISSOR_2',
    0x42: 'ALPHA_1', 0x43: 'ALPHA_2', 0x44: 'DIMX', 0x45: 'DTHE', 0x46: 'COLCLAMP',
    0x47: 'TEST_1', 0x48: 'TEST_2', 0x49: 'PABE', 0x4a: 'FBA_1', 0x4b: 'FBA_2',
    0x4c: 'FRAME_1', 0x4d: 'FRAME_2', 0x4e: 'ZBUF_1', 0x4f: 'ZBUF_2',
    0x50: 'BITBLTBUF', 0x51: 'TRXPOS', 0x52: 'TRXREG', 0x53: 'TRXDIR', 0x54: 'HWREG',
    0x60: 'SIGNAL', 0x61: 'FINISH', 0x62: 'LABEL',
}
PACKED_NAMES = {
    0: 'PRIM', 1: 'RGBAQ', 2: 'STQ', 3: 'UV', 4: 'XYZF2', 5: 'XYZ2',
    6: 'TEX0_1', 7: 'TEX0_2', 8: 'CLAMP_1', 9: 'CLAMP_2', 0xa: 'FOG',
    0xc: 'XYZF3', 0xd: 'XYZ3', 0xe: 'A_D', 0xf: 'NOP',
}
ATST = ['NEVER', 'ALWAYS', 'LESS', 'LEQUAL', 'EQUAL', 'GEQUAL', 'GREATER', 'NOTEQUAL']
ZTST = ['NEVER', 'ALWAYS', 'GEQUAL', 'GREATER']
AFAIL = ['KEEP', 'FB_ONLY', 'ZB_ONLY', 'RGB_ONLY']
PSM = {0: 'PSMCT32', 1: 'PSMCT24', 2: 'PSMCT16', 10: 'PSMCT16S', 19: 'PSMT8',
       20: 'PSMT4', 27: 'PSMT8H', 36: 'PSMT4HL', 44: 'PSMT4HH', 48: 'PSMZ32',
       49: 'PSMZ24', 50: 'PSMZ16', 58: 'PSMZ16S'}
REQ = {'PRIM', 'RGBAQ', 'UV', 'ST', 'FOG', 'TEX0_1', 'TEX0_2', 'CLAMP_1', 'CLAMP_2',
       'TEX1_1', 'TEX1_2', 'TEX2_1', 'TEX2_2', 'XYOFFSET_1', 'XYOFFSET_2',
       'PRMODECONT', 'PRMODE', 'TEXCLUT', 'SCANMSK', 'MIPTBP1_1', 'MIPTBP1_2',
       'MIPTBP2_1', 'MIPTBP2_2', 'TEXA', 'FOGCOL', 'SCISSOR_1', 'SCISSOR_2',
       'ALPHA_1', 'ALPHA_2', 'DIMX', 'DTHE', 'COLCLAMP', 'TEST_1', 'TEST_2', 'PABE',
       'FBA_1', 'FBA_2', 'FRAME_1', 'FRAME_2', 'ZBUF_1', 'ZBUF_2', 'BITBLTBUF',
       'TRXPOS', 'TRXREG', 'TRXDIR'}


def u32(b, o=0):
    return struct.unpack_from('<I', b, o)[0]


def load_dump(path):
    if path.endswith('.zst'):
        try:
            return subprocess.check_output(['zstd', '-dc', path])
        except (OSError, subprocess.CalledProcessError) as e:
            sys.exit('gsdump_inspect: no puedo descomprimir %s con zstd: %s' % (path, e))
    with open(path, 'rb') as f:
        return f.read()


def read_header(d, path):
    if len(d) < 44 or u32(d, 0) != 0xFFFFFFFF:
        sys.exit('gsdump_inspect: %s no es un GS dump moderno (magic 0xFFFFFFFF)' % path)
    hs = u32(d, 4)
    state_version = u32(d, 8)
    state_size = u32(d, 12)
    serial_off = u32(d, 16)
    serial_size = u32(d, 20)
    crc = u32(d, 24)
    sw, sh = u32(d, 28), u32(d, 32)
    shot_off, shot_size = u32(d, 36), u32(d, 40)
    hdr_base = 8
    serial = d[hdr_base + serial_off:hdr_base + serial_off + serial_size].split(b'\0')[0].decode('latin1', 'replace')
    shot_end = hdr_base + shot_off + shot_size
    # ARMSX2/PCSX2 anteponen a veces "PROV" + version al estado congelado.
    state_start = shot_end + (8 if d[shot_end:shot_end + 4] == b'PROV' else 0)
    if state_start + state_size + 0x2000 > len(d):
        sys.exit('gsdump_inspect: cabecera incoherente (estado/registros fuera del fichero)')
    pkt_start = state_start + state_size + 0x2000
    return dict(header_size=hs, state_version=state_version, state_size=state_size,
                crc=crc, serial=serial, width=sw, height=sh, shot_size=shot_size,
                state_start=state_start, pkt_start=pkt_start)


def read_packets(d, hdr):
    """Devuelve [(field, [payloads transfer], {0: n, 1: n, ...})] y cuenta paquetes."""
    pos = hdr['pkt_start']
    frames, cur, n = [], [], collections.Counter()
    fields = []
    while pos < len(d):
        t = d[pos]
        if t == 0:
            if pos + 6 > len(d):
                break
            sz = u32(d, pos + 2)
            if pos + 6 + sz > len(d):
                break
            cur.append(d[pos + 6:pos + 6 + sz])
            n[0] += 1
            pos += 6 + sz
        elif t == 1:
            if pos + 2 > len(d):
                break
            field = d[pos + 1]
            fields.append(field)
            frames.append((field, cur, n.copy()))
            cur = []
            n = collections.Counter()
            pos += 2
        elif t == 2:
            if pos + 5 > len(d):
                break
            n[2] += 1
            pos += 5
        elif t == 3:
            if pos + 1 + 0x2000 > len(d):
                break
            n[3] += 1
            pos += 1 + 0x2000
        else:
            break
    if cur:
        frames.append((fields[-1] if fields else 0, cur, n.copy()))
    return frames


def parse_gif_frame(payloads):
    """Parsea paquetes GIF de un frame; devuelve grupos de vertices y estado final."""
    data = b''.join(payloads)
    regs = collections.defaultdict(int)
    curv = {'r': 0, 'g': 0, 'b': 0, 'a': 128, 'u': 0, 'v': 0, 's': 0.0, 't': 0.0, 'q': 1.0}
    groups, curg = [], None
    o, n = 0, len(data)

    def setreg(name, val):
        val &= (1 << 64) - 1
        if name == 'RGBAQ':
            curv['r'], curv['g'] = val & 0xff, (val >> 8) & 0xff
            curv['b'], curv['a'] = (val >> 16) & 0xff, (val >> 24) & 0xff
            qb = (val >> 32) & 0xffffffff
            if qb:
                curv['q'] = struct.unpack('<f', struct.pack('<I', qb))[0]
        elif name == 'UV':
            curv['u'], curv['v'] = val & 0x3fff, (val >> 16) & 0x3fff
        elif name in ('STQ', 'ST'):
            curv['s'], curv['t'] = struct.unpack('<2f', struct.pack('<Q', val)[:8])
        elif name == 'PRIM':
            regs['PRIM'] = val & 0x7ff
        else:
            regs[name] = val

    def state_key():
        p = regs['PRIM']
        sf = '2' if (p >> 9) & 1 else '1'
        return (p, regs['TEX0_' + sf], regs['TEX1_' + sf], regs['CLAMP_' + sf],
                regs['TEST_' + sf], regs['ALPHA_' + sf], regs['FRAME_' + sf],
                regs['ZBUF_' + sf], regs['XYOFFSET_' + sf], regs['TEXA'],
                regs['MIPTBP1_' + sf], regs['MIPTBP2_' + sf], regs['FBA_' + sf])

    def kick(x, y, z, adc):
        nonlocal curg
        k = state_key()
        if curg is None or curg['key'] != k:
            if curg is not None and curg['count'] > 0:
                groups.append(curg)
            curg = dict(key=k, count=0, adc=0, verts=[])
        curg['count'] += 1
        curg['adc'] += 1 if adc else 0
        # GS: la UV real es S/Q,T/Q (la Q va en el registro RGBAQ; p.ej. PES 6
        # envia S,T multiplicados por Q en las sombras texturadas).
        q = curv.get('q', 1.0)
        s_eff, t_eff = curv['s'], curv['t']
        if q and abs(q) > 1e-20:
            s_eff /= q
            t_eff /= q
        elif not (s_eff or t_eff):
            s_eff, t_eff = 0.0, 0.0
        curg['verts'].append((x, y, z, curv['r'], curv['g'], curv['b'], curv['a'],
                              curv['u'], curv['v'], s_eff, t_eff, adc))

    while o + 16 <= n:
        tag, r64 = struct.unpack_from('<QQ', data, o)
        nloop = tag & 0x7fff
        pre = (tag >> 46) & 1
        primtag = (tag >> 47) & 0x7ff
        flg = (tag >> 58) & 3
        nreg = (tag >> 60) & 0xf or 16
        o += 16
        if nloop == 0:
            continue
        if flg == 0:                                      # PACKED
            if pre:
                setreg('PRIM', primtag)
            for _ in range(nloop):
                for i in range(nreg):
                    if o + 16 > n:
                        return groups, regs
                    e = data[o:o + 16]
                    o += 16
                    nm = PACKED_NAMES.get((r64 >> (4 * i)) & 0xf, 'NOP')
                    if nm == 'A_D':
                        ad = e[8] & 0x7f
                        nm2 = ADDR_NAMES.get(ad)
                        val = struct.unpack_from('<Q', e, 0)[0]
                        if nm2 in ('XYZF2', 'XYZF3', 'XYZ2', 'XYZ3'):
                            x, y = struct.unpack_from('<HH', e, 0)
                            kick(x, y, val >> 32, nm2 in ('XYZF3', 'XYZ3'))
                        elif nm2:
                            setreg(nm2, val)
                    elif nm == 'PRIM':
                        setreg('PRIM', u32(e, 0))
                    elif nm == 'RGBAQ':
                        setreg('RGBAQ', e[0] | (e[4] << 8) | (e[8] << 16) | (e[12] << 24))
                    elif nm == 'UV':
                        setreg('UV', (u32(e, 0) & 0x3fff) | ((u32(e, 4) & 0x3fff) << 16))
                    elif nm == 'STQ':
                        # PCSX2 16-byte block: S, T, Q, extra (float32). La UV
                        # real es S/Q,T/Q; Q no viene en RGBAQ en PACKED.
                        s, t, q, _ = struct.unpack_from('<4f', e, 0)
                        curv['s'], curv['t'] = s, t
                        if q:
                            curv['q'] = q
                    elif nm in ('XYZF2', 'XYZF3'):
                        x, y = struct.unpack_from('<H', e, 0)[0], struct.unpack_from('<H', e, 4)[0]
                        w2, w3 = u32(e, 8), u32(e, 12)
                        adc = nm == 'XYZF3' or ((w3 >> 15) & 1) != 0
                        kick(x, y, (w2 >> 4) & 0xffffff, adc)
                    elif nm in ('XYZ2', 'XYZ3'):
                        x, y = struct.unpack_from('<H', e, 0)[0], struct.unpack_from('<H', e, 4)[0]
                        adc = nm == 'XYZ3' or ((u32(e, 12) >> 15) & 1) != 0
                        kick(x, y, u32(e, 8), adc)
                    elif nm in REQ or nm in ('ST',):
                        setreg(nm, struct.unpack_from('<Q', e, 0)[0])
        elif flg == 1:                                    # REGLIST
            total = nloop * nreg
            for t in range(total):
                if o + 8 > n:
                    return groups, regs
                e = data[o:o + 8]
                o += 8
                nm = PACKED_NAMES.get((r64 >> (4 * (t % nreg))) & 0xf, 'NOP')
                if nm in ('XYZF2', 'XYZF3'):
                    x, y = struct.unpack_from('<HH', e, 0)
                    z = struct.unpack_from('<I', e, 4)[0] & 0xffffff
                    kick(x, y, z, nm == 'XYZF3')
                elif nm == 'PRIM':
                    setreg('PRIM', u32(e, 0))
                elif nm in REQ:
                    setreg(nm, struct.unpack_from('<Q', e, 0)[0])
        else:                                             # IMAGE / IMAGE2
            if o + nloop * 16 > n:
                return groups, regs
            o += nloop * 16
    if curg is not None and curg['count'] > 0:
        groups.append(curg)
    return groups, regs


def hexn(v, bits):
    return '%0*X' % ((bits + 3) // 4, v & ((1 << bits) - 1))


def decode_state(key):
    p, t0, t1, cl, test, alpha, frame, zb, xyo, texa, mipt1, mipt2, fba = key
    d = {}
    d['prim_raw'] = p
    d['ptype'] = p & 7
    d['iip'], d['tme'], d['fge'], d['abe'] = (p >> 3) & 1, (p >> 4) & 1, (p >> 5) & 1, (p >> 6) & 1
    d['fst'], d['ctxt'], d['fix'] = (p >> 8) & 1, (p >> 9) & 1, (p >> 10) & 1
    d['tbp'] = t0 & 0x3fff
    d['tbw'] = (t0 >> 14) & 0x3f
    d['psm'] = (t0 >> 20) & 0x3f
    d['tw'] = (t0 >> 26) & 0xf
    d['th'] = (t0 >> 30) & 0xf
    d['tcc'] = (t0 >> 34) & 1
    d['tfx'] = (t0 >> 35) & 3
    d['cbp'] = (t0 >> 37) & 0x3fff
    d['cpsm'] = (t0 >> 51) & 0xf
    d['csm'] = (t0 >> 55) & 1
    d['csa'] = (t0 >> 56) & 0x1f
    d['cld'] = (t0 >> 61) & 7
    d['lcm'] = t1 & 1
    d['mxl'] = (t1 >> 2) & 7
    d['mmag'] = (t1 >> 5) & 1
    d['mmin'] = (t1 >> 6) & 7
    d['mtba'] = (t1 >> 9) & 1
    d['wms'], d['wmt'] = cl & 3, (cl >> 2) & 3
    d['minu'], d['maxu'] = (cl >> 4) & 0x3ff, (cl >> 14) & 0x3ff
    d['minv'], d['maxv'] = (cl >> 24) & 0x3ff, (cl >> 34) & 0x3ff
    d['ate'] = test & 1
    d['atst'] = (test >> 1) & 7
    d['aref'] = (test >> 4) & 0xff
    d['afail'] = (test >> 12) & 3
    d['date'], d['datm'] = (test >> 14) & 1, (test >> 15) & 1
    d['zte'] = (test >> 16) & 1
    d['ztst'] = (test >> 17) & 3
    d['alpha'] = alpha & 0xff
    d['aa'], d['ab'], d['ac'], d['ad'] = alpha & 3, (alpha >> 2) & 3, (alpha >> 4) & 3, (alpha >> 6) & 3
    d['afix'] = (alpha >> 32) & 0xff
    d['fbp'], d['fbw'], d['fpsm'] = frame & 0x1ff, (frame >> 16) & 0x3f, (frame >> 24) & 0x3f
    d['zbp'], d['zpsm'], d['zmsk'] = zb & 0x1ff, (zb >> 24) & 0x3f, (zb >> 32) & 1
    d['ofx'] = xyo & 0xffff
    d['ofy'] = (xyo >> 32) & 0xffff
    return d


def blend_recipe(st):
    """Traduce ALPHA (A,B,C,D,FIX) a una descripcion legible."""
    a, b, c, d, fix = st['aa'], st['ab'], st['ac'], st['ad'], st['afix']
    if a == b and d == 0:
        return 'opaque'
    if a == 0 and b == 1 and c == 0 and d == 1:
        return 'blend src-over (Cs-Cd)*As/128+Cd'
    if a == 0 and b == 1 and c == 1 and d == 1:
        return 'blend dst-alpha'
    if a == 0 and b == 1 and c == 2 and d == 1:
        return 'blend FIX=%d' % fix
    if a == 0 and b == 2 and c in (0, 2) and d == 1:
        return 'additive'
    if a == 2 and b == 0 and c in (0, 2) and d == 1:
        return 'subtractive'
    return 'A=%d B=%d C=%d D=%d FIX=%d' % (a, b, c, d, fix)


def fmt_draw(gi, g):
    s = decode_state(g['key'])
    psm = PSM.get(s['psm'], str(s['psm']))
    filters = 'mag=%s min=%s mxl=%d mtba=%d' % ('linear' if s['mmag'] else 'nearest',
                                                'linear' if (s['mmin'] == 1 or s['mmin'] & 4) else 'nearest',
                                                s['mxl'], s['mtba'])
    clamp = 'wms=%d wmt=%d' % (s['wms'], s['wmt'])
    if s['wms'] == 1 or s['wmt'] == 1:
        clamp += ' %d..%d %d..%d' % (s['minu'], s['maxu'], s['minv'], s['maxv'])
    test = 'ate=%d atst=%s aref=%d afail=%s zte=%d ztst=%s' % (
        s['ate'], ATST[s['atst']], s['aref'], AFAIL[s['afail']], s['zte'], ZTST[s['ztst']])
    cols = collections.Counter((v[3], v[4], v[5], v[6]) for v in g['verts'])
    colstr = ' '.join('%02x%02x%02x%02x' % c for c, _ in cols.most_common(3))
    xs = [(v[0] - s['ofx']) / 16.0 for v in g['verts']]
    ys = [(v[1] - s['ofy']) / 16.0 for v in g['verts']]
    sts = [(v[9], v[10]) for v in g['verts']]
    line = ('g%03d n=%4d (adc=%d) prim=%X type=%d tme=%d abe=%d fge=%d iip=%d ctxt=%d | '
            'TEX0 tbp=%s(%06X) tbw=%d %s %dx%d tcc=%d tfx=%d cbp=%X cpsm=%d csm=%d csa=%d cld=%d | '
            'TEX1 lcm=%d %s | CLAMP %s | TEST %s | ALPHA %02X %s | FRAME fbp=%X fbw=%d psm=%X | '
            'ZBUF zbp=%X psm=%X | XY=%X,%X | colors=%s | ST %.4f..%.4f %.4f..%.4f | '
            'screen %.1f..%.1f %.1f..%.1f') % (
        gi, g['count'], g['adc'], s['prim_raw'], s['ptype'], s['tme'], s['abe'], s['fge'], s['iip'], s['ctxt'],
        hexn(s['tbp'], 14), s['tbp'] * 256, s['tbw'], psm, 1 << s['tw'], 1 << s['th'], s['tcc'], s['tfx'],
        s['cbp'], s['cpsm'], s['csm'], s['csa'], s['cld'], s['lcm'], filters, clamp, test,
        s['alpha'], blend_recipe(s), s['fbp'], s['fbw'], s['fpsm'], s['zbp'], s['zpsm'],
        s['ofx'], s['ofy'], colstr,
        min(v[9] for v in g['verts']), max(v[9] for v in g['verts']),
        min(v[10] for v in g['verts']), max(v[10] for v in g['verts']),
        min(xs), max(xs), min(ys), max(ys))
    return line


# Tablas del layout PSMT8 de la GS (manual GS 6.0 / lib.ts de Silent Hill Museum).
# La pagina PSMT8 es de 128x64 pixeles (8 KB = 32 bloques de 256 B); cada bloque
# es de 16x16 bytes y dentro hay 4 columnas de 4 filas con el byte intercalado.
_PSMT8_BLOCK = (0, 1, 4, 5, 16, 17, 20, 21,
                2, 3, 6, 7, 18, 19, 22, 23,
                8, 9, 12, 13, 24, 25, 28, 29,
                10, 11, 14, 15, 26, 27, 30, 31)
_PSMT8_COLUMN_0 = ([0, 1, 4, 5, 8, 9, 12, 13] * 2 +
                    [2, 3, 6, 7, 10, 11, 14, 15] * 2 +
                    [8, 9, 12, 13, 0, 1, 4, 5] * 2 +
                    [10, 11, 14, 15, 2, 3, 6, 7] * 2)
_PSMT8_COLUMN_1 = ([8, 9, 12, 13, 0, 1, 4, 5] * 2 +
                    [10, 11, 14, 15, 2, 3, 6, 7] * 2 +
                    [0, 1, 4, 5, 8, 9, 12, 13] * 2 +
                    [2, 3, 6, 7, 10, 11, 14, 15] * 2)
_PSMT8_COLUMN = (_PSMT8_COLUMN_0, _PSMT8_COLUMN_1)
_PSMT8_BYTE = ([0] * 8 + [2] * 8) * 2 + ([1] * 8 + [3] * 8) * 2


def _unswizzle8(buf, w, h):
    """PSMT8 VRAM -> un indice (0..255) por pixel en orden lineal."""
    out = bytearray(w * h)
    dbw = max(1, w >> 7)
    for y in range(h):
        page_y, py = y >> 6, y & 0x3F
        for x in range(w):
            page = (x >> 7) + page_y * dbw
            px = x & 0x7F
            block_x, block_y = px >> 4, py >> 4
            block = _PSMT8_BLOCK[block_x + (block_y << 3)]
            bx, by = px - (block_x << 4), py - (block_y << 4)
            column = by >> 2
            cy = by - (column << 2)
            ci = bx + (cy << 4)
            cw = _PSMT8_COLUMN[column & 1][ci]
            cb = _PSMT8_BYTE[ci]
            i = (((page << 11) + (block << 6) + (column << 4) + cw) << 2) + cb
            out[y * w + x] = buf[i] if i < len(buf) else 0
    return out


# Tablas del layout PSMT4 de la GS (manual GS / Silent Hill Museum gs/lib.ts).
# Ojo: el layout PSMT4 de la VRAM NO es el de Swizzle4to32 (ESE era el error anterior).
_PSMCT32_BLOCK = (0, 1, 4, 5, 16, 17, 20, 21, 2, 3, 6, 7, 18, 19, 22, 23,
                  8, 9, 12, 13, 24, 25, 28, 29, 10, 11, 14, 15, 26, 27, 30, 31)
_PSMCT32_COLUMN = (0, 1, 4, 5, 8, 9, 12, 13, 2, 3, 6, 7, 10, 11, 14, 15)
_PSMT4_BLOCK = (0, 2, 8, 10, 1, 3, 9, 11, 4, 6, 12, 14, 5, 7, 13, 15,
                16, 18, 24, 26, 17, 19, 25, 27, 20, 22, 28, 30, 21, 23, 29, 31)
_PSMT4_COLUMN_0 = ([0, 1, 4, 5, 8, 9, 12, 13] * 4 + [2, 3, 6, 7, 10, 11, 14, 15] * 4 +
                    [8, 9, 12, 13, 0, 1, 4, 5] * 4 + [10, 11, 14, 15, 2, 3, 6, 7] * 4)
_PSMT4_COLUMN_1 = ([8, 9, 12, 13, 0, 1, 4, 5] * 4 + [10, 11, 14, 15, 2, 3, 6, 7] * 4 +
                    [0, 1, 4, 5, 8, 9, 12, 13] * 4 + [2, 3, 6, 7, 10, 11, 14, 15] * 4)
_PSMT4_COLUMN = (_PSMT4_COLUMN_0, _PSMT4_COLUMN_1)
_PSMT4_BYTE = tuple(v for r in (0, 2, 4, 6, 0, 2, 4, 6, 1, 3, 5, 7, 1, 3, 5, 7)
                     for v in (r,) * 8)


def _psmct32_offset(x, y, dbw=1, base=0):
    """Byte offset of a PSMCT32 pixel in a CLUT/page (base in 64-word blocks)."""
    page = (x >> 6) + (y >> 5) * dbw
    px, py = x & 0x3F, y & 0x1F
    block_x, block_y = px >> 3, py >> 3
    block = _PSMCT32_BLOCK[block_x + (block_y << 3)]
    bx, by = px - (block_x << 3), py - (block_y << 3)
    column = by >> 1
    cy = by - (column << 1)
    cw = _PSMCT32_COLUMN[bx + (cy << 3)]
    return (((page << 11) + ((base + block) << 6) + (column << 4) + cw) << 2)


def _clut_rgba(vram, cbp, idx, bpp):
    """Color (R,G,B,A) of a CLUT index in the GS's native interleaved layout."""
    if bpp == 4:
        x, y = idx & 7, (idx >> 3) & 1
    else:
        y = (idx & 0xE0) >> 4
        x = idx & 0x07
        if idx & 0x08:
            y += 1
        if idx & 0x10:
            x += 8
    off = cbp * 256 + _psmct32_offset(x, y, 1, 0)
    return vram[off:off + 4]


def _unswizzle4(buf, w, h):
    """PSMT4 VRAM -> one nibble index (0..15) per pixel, in linear order."""
    out = bytearray(w * h)
    dbw = max(1, w >> 7)
    for y in range(h):
        py = y & 0x7F
        page_y, block_y = y >> 7, py >> 4
        for x in range(w):
            page = (x >> 7) + page_y * dbw
            px = x & 0x7F
            block_x = px >> 5
            block = _PSMT4_BLOCK[block_x + (block_y << 2)]
            bx, by = px - (block_x << 5), py - (block_y << 4)
            column = by >> 2
            cy = by - (column << 2)
            cw = _PSMT4_COLUMN[column & 1][bx + (cy << 5)]
            cb = _PSMT4_BYTE[bx + (cy << 5)]
            i = (((page << 11) + (block << 6) + (column << 4) + cw) << 2) + (cb >> 1)
            v = buf[i] if i < len(buf) else 0
            out[y * w + x] = (v >> 4) & 0xF if (cb & 1) else v & 0xF
    return out


def _csm1(i):
    return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)


def _png(path, w, h, rgba):
    raw = b''.join(b'\x00' + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(tag, data):
        c = tag + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n')
        f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b'IDAT', zlib.compress(raw, 6)))
        f.write(chunk(b'IEND', b''))


def vram_snapshot(d, hdr):
    """VRAM de 4 MB del estado congelado.

    En estado v9 la VRAM empieza en state_start + 425 (cabecera de 425 B); los
    state_size - 4 MB restantes incluyen 84 B de cola, por lo que usar solo
    state_size - 4 MB como prefijo desplazaba la lectura 84 B. Para versiones
    anteriores se conserva el calculo por el final del bloque."""
    if hdr.get('state_version') == 9:
        prefix = 425
    else:
        prefix = hdr['state_size'] - 4 * 1024 * 1024
    if prefix < 0 or prefix + 4 * 1024 * 1024 > hdr['state_size']:
        sys.exit('gsdump_inspect: estado sin VRAM de 4 MB')
    s = hdr['state_start'] + prefix
    if s + 4 * 1024 * 1024 > len(d):
        sys.exit('gsdump_inspect: VRAM fuera del dump')
    return d[s:s + 4 * 1024 * 1024]


def cmd_tex(d, hdr, frames, a):
    """Extrae una textura de VRAM; si no se dan parametros, usa el primer draw con ese TBP."""
    tbp = a.tbp
    if tbp is None:
        sys.exit('gsdump_inspect: falta TBP (--tbp HEX)')
    st = None
    if frames:
        groups, _ = parse_gif_frame(frames[0][1])
        for g in groups:
            s = decode_state(g['key'])
            if s['tme'] and s['tbp'] == tbp:
                st = s
                break
    if st is None:
        st = dict(psm=19, tw=8, th=7, cbp=0, csm=0, csa=0)
    psm = (a.psm if a.psm is not None else st['psm'])
    w = a.width if a.width else (1 << st['tw'])
    h = a.height if a.height else (1 << st['th'])
    cbp = a.cbp if a.cbp is not None else st['cbp']
    csm = a.csm if a.csm is not None else st['csm']
    csa = a.csa if a.csa is not None else st['csa']
    if psm not in (19, 20):
        sys.exit('gsdump_inspect: PSM %d no soportado para tex (solo PSMT8=19/PSMT4=20)' % psm)
    vram = vram_snapshot(d, hdr)
    raw = vram[tbp * 256:tbp * 256 + (w * h if psm == 19 else w * h // 2)]
    idx = _unswizzle4(raw, w, h) if psm == 20 else _unswizzle8(raw, w, h)
    rgba = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            i = idx[y * w + x]
            r, g, b, al = _clut_rgba(vram, cbp, i, 4 if psm == 20 else 8)
            o = (y * w + x) * 4
            rgba[o:o + 4] = bytes((r, g, b, min(255, al * 2)))
    _png(a.out, w, h, rgba)
    print('textura tbp=%04x cbp=%04x psm=%d %dx%d csm=%d csa=%d -> %s' % (
        tbp, cbp, psm, w, h, csm, csa, a.out))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('cmd', choices=['info', 'draws', 'tex'])
    ap.add_argument('dump')
    ap.add_argument('--frame', type=int, default=0)
    ap.add_argument('--tbp', type=lambda x: int(x, 0), default=None)
    ap.add_argument('--min-verts', type=int, default=2)
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--out', help='PNG de salida para tex')
    ap.add_argument('--psm', type=int, help='PSMT8=19, PSMT4=20 (por defecto del draw)')
    ap.add_argument('--width', type=int)
    ap.add_argument('--height', type=int)
    ap.add_argument('--cbp', type=lambda x: int(x, 0))
    ap.add_argument('--csm', type=int)
    ap.add_argument('--csa', type=int)
    a = ap.parse_args()
    d = load_dump(a.dump)
    hdr = read_header(d, a.dump)
    frames = read_packets(d, hdr)
    if a.cmd == 'info':
        print('serial:', hdr['serial'], ' crc=%08X' % hdr['crc'])
        print('resolucion captura: %dx%d  estado v%d (%d B)  inicio paquetes=0x%X' % (
            hdr['width'], hdr['height'], hdr['state_version'], hdr['state_size'], hdr['pkt_start']))
        print('frames:', len(frames))
        for i, (field, trs, cnt) in enumerate(frames):
            print('  frame %d: field=%d transfers=%d bytes=%d vsync=%d regs=%d readfifo=%d' % (
                i, field, len(trs), sum(len(x) for x in trs), cnt[1], cnt[3], cnt[2]))
        return 0
    if a.cmd == 'tex':
        if not a.out:
            sys.exit('gsdump_inspect: tex necesita --out')
        cmd_tex(d, hdr, frames, a)
        return 0
    if a.frame < 0 or a.frame >= len(frames):
        sys.exit('gsdump_inspect: frame %d fuera de rango (0..%d)' % (a.frame, len(frames) - 1))
    field, payloads, _ = frames[a.frame]
    groups, _ = parse_gif_frame(payloads)
    minv = 1 if a.all else max(1, a.min_verts)
    shown = 0
    for gi, g in enumerate(groups):
        if g['count'] < minv:
            continue
        s = decode_state(g['key'])
        if a.tbp is not None and s['tbp'] != a.tbp:
            continue
        print(fmt_draw(gi, g))
        shown += 1
    print('frame %d: %d grupos, %d vertices; mostrados %d' % (
        a.frame, len(groups), sum(g['count'] for g in groups), shown), file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
