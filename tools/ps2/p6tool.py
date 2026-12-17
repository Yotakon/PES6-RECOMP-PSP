#!/usr/bin/env python3
"""p6tool -- Etapa 1: inspector/extractor de P6PAK + hex dump formateado.

Documentacion de referencia (unica fuente de verdad):
  - docs/56-formato-p6pak.md : P6PAK v1, P6M2, P6TX (little-endian)
  - docs/65-carga-directa-estadio-psp.md : tipo 6 P6PAK_STAD (stad1_main.bin directo)

Uso:
  p6tool.py info PACK [--hexdump FILE] [--start OFF] [--length LEN]
  p6tool.py extract PACK OUTDIR [--entries 0,2,5] [--dump-bytes N]
  p6tool.py hexdump PACK OFFSET LENGTH [--out FILE]
  p6tool.py vif ARCHIVO [--model N] [--hexdump FILE] [--verbose]

Etapa 1 lee la cabecera y el indice P6PAK (campos documentados) y extrae los datos tal
cual. Etapa 2 parsea los bloques VIF PS2 de un estadio (paquete de 5 bloques de docs/54,
contenedor de modelos o un bloque de modelo 03 00 FF FF) y resume modelos, trozos,
submeshes y comandos VIF, con hex dump formateado opcional.

Nota de alcance: un P6PAK (docs/56) guarda P6M2/P6TX, no VIF PS2. El VIF del estadio hay
que darselo a la etapa 2 desde el paquete PS2 (p. ej. entrada base+8 de 0_text.afs) o un
bloque de modelo extraido; la etapa 3 lo convierte a geometria y la etapa 4 escribe P6M2.

Campos documentados en docs/56 para la cabecera (16 B) y cada entrada del indice (32 B):
  cabecera: "P6PK" (50 36 50 4B), u32 version=1, u32 n, u32 reservado.
  indice:   u32 id, type, flags, offset, size, crc32, version, reservado
  type:     1=P6TX(textura), 2=P6M2(malla), 3=animacion, 4=esqueleto, 5=escudo;
            docs/65 anade 6=P6PAK_STAD (stad1_main.bin directo de PSP).
  offset/size apuntan al pack; datos alineados a 16 B; crc32 (zlib) verificado al leer.

TODO: VERIFICAR (no documentado en docs/56):
  - significado de flags (cabecera de indice y P6M2/P6TX) y reservado;
  - valor esperado del campo `version` de cada entrada del indice (se muestra tal cual);
  - si el orden del indice o la alineacion 16 B son obligatorios o solo convencion.
"""
import argparse
import os
import struct
import sys
import zlib
from collections import Counter

MAGIC_PAK = b"P6PK"
TYPE_NAMES = {
    1: "P6TX (textura)",
    2: "P6M2 (malla)",
    3: "animacion",
    4: "esqueleto",
    5: "escudo",
    6: "P6PAK_STAD (estadio PSP directo, docs/65)",
}
TYPE_MAGIC = {1: b"P6TX", 2: b"P6M2"}


class P6PakError(Exception):
    pass


def hexdump(data, base=0, limit=None):
    """Devuelve lineas de hex dump: offset hex, 16 bytes/columna y ASCII imprimible."""
    if limit is not None:
        data = data[:limit]
    lines = []
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        hx = " ".join("%02x" % b for b in chunk)
        hx = hx.ljust(16 * 3 - 1)
        asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        lines.append("%08X  %s  |%s|" % (base + i, hx, asc))
    return "\n".join(lines)


def write_hexdump(path, data, base=0, limit=None, title=None):
    """Escribe el hex dump en `path` (si path es None, lo devuelve como texto)."""
    text = hexdump(data, base=base, limit=limit)
    if title:
        text = "; %s\n" % title + text
    if path is None:
        return text
    with open(path, "w", encoding="utf-8") as f:
        f.write(text + ("\n" if text else ""))
    return text


class Entry:
    __slots__ = ("index", "id", "type", "flags", "offset", "size", "crc32",
                 "version", "reserved", "calc_crc", "data")

    def __init__(self, index, fields):
        (self.id, self.type, self.flags, self.offset, self.size,
         self.crc32, self.version, self.reserved) = fields
        self.index = index
        self.calc_crc = None
        self.data = b""

    @property
    def crc_ok(self):
        return self.calc_crc is not None and self.calc_crc == self.crc32


class P6Pak:
    """Lector P6PAK v1 segun docs/56 (cabecera 16 B + indice n*32 B)."""

    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            self.raw = f.read()
        self.errors = []
        self.warnings = []
        self.header = {}
        self.entries = []
        self._parse()

    def _parse(self):
        d = self.raw
        if len(d) < 16:
            raise P6PakError("P6PAK corto: %d bytes (< cabecera de 16 B)" % len(d))
        magic, version, n, reserved = struct.unpack_from("<4s3I", d, 0)
        self.header = dict(magic=magic, version=version, n=n, reserved=reserved)
        if magic != MAGIC_PAK:
            self.errors.append("magic de cabecera %r != b'P6PK'" % (magic,))
        if version != 1:
            self.warnings.append("version de cabecera=%d (docs/56: 1)" % version)
        need = 16 + 32 * n
        if need > len(d):
            raise P6PakError("indice P6PAK fuera de rango: necesita %d B, archivo %d B" % (need, len(d)))
        for i in range(n):
            fields = struct.unpack_from("<8I", d, 16 + 32 * i)
            e = Entry(i, fields)
            if e.offset % 16 != 0:
                self.errors.append("entrada %d: offset 0x%X no alineado a 16 B (docs/56)" % (i, e.offset))
            if e.offset + e.size > len(d):
                self.errors.append("entrada %d: datos [0x%X..0x%X) fuera del archivo (%d B)" %
                                   (i, e.offset, e.offset + e.size, len(d)))
            else:
                e.data = d[e.offset:e.offset + e.size]
                e.calc_crc = zlib.crc32(e.data) & 0xFFFFFFFF
                if e.calc_crc != e.crc32:
                    self.errors.append("entrada %d: CRC32 0x%08X != calculado 0x%08X" %
                                       (i, e.crc32, e.calc_crc))
            self.entries.append(e)

    def entry(self, idx):
        if idx < 0 or idx >= len(self.entries):
            raise P6PakError("indice %d fuera de rango (0..%d)" % (idx, len(self.entries) - 1))
        return self.entries[idx]

    def head_bytes(self):
        """Cabecera + indice completos."""
        need = 16 + 32 * self.header["n"]
        return self.raw[:need]


def cmd_info(a):
    p = P6Pak(a.pack)
    h = p.header
    print("P6PAK: %s" % a.pack)
    print("  archivo: %d bytes" % len(p.raw))
    print("  cabecera: magic=%r version=%d n=%d reservado=0x%08X" %
          (h["magic"], h["version"], h["n"], h["reserved"]))
    if p.errors:
        print("  ERRORES estructurales/CRC: %d" % len(p.errors))
        for e in p.errors:
            print("    - " + e)
    if p.warnings:
        for w in p.warnings:
            print("  AVISO: " + w)
    print("  indice (%d entradas):" % len(p.entries))
    for e in p.entries:
        data = e.data
        magic = data[:4] if len(data) >= 4 else data
        extra = "magic=%r" % magic
        exp = TYPE_MAGIC.get(e.type)
        if exp is not None:
            extra += " %s" % ("OK" if magic == exp else "INESPERADO (se esperaba %r)" % exp)
        print("    [%3d] id=0x%08X type=%d %-34s flags=0x%08X off=0x%08X size=%d "
              "crc=0x%08X(%s) ver=%d res=0x%08X %s" %
              (e.index, e.id, e.type, TYPE_NAMES.get(e.type, "desconocido"),
               e.flags, e.offset, e.size, e.crc32,
               "OK" if e.crc_ok else "MAL", e.version, e.reserved, extra))
    if a.hexdump:
        start = a.start if a.start is not None else 0
        if start < 0 or start > len(p.raw):
            sys.exit("p6tool: --start fuera del archivo")
        length = a.length if a.length is not None else (len(p.raw) - start)
        if length < 0:
            sys.exit("p6tool: --length negativo")
        write_hexdump(a.hexdump, p.raw[start:start + length], base=start,
                      title="P6PAK %s offset=0x%X length=%d" % (os.path.basename(a.pack), start, length))
        print("  hexdump: %s (%d bytes desde 0x%X)" % (a.hexdump, min(length, len(p.raw) - start), start))
    if p.errors:
        return 1
    return 0


def cmd_extract(a):
    p = P6Pak(a.pack)
    os.makedirs(a.outdir, exist_ok=True)
    wanted = None
    if a.entries:
        wanted = []
        for x in a.entries.split(","):
            x = x.strip()
            if not x:
                continue
            n = int(x, 0)
            if n < 0 or n >= len(p.entries):
                sys.exit("p6tool: entrada %s fuera de rango (0..%d)" % (x, len(p.entries) - 1))
            wanted.append(n)
    # Hex dump de cabecera + indice para diagnosticar offsets/tablas.
    write_hexdump(os.path.join(a.outdir, "p6pak_head.hex.txt"), p.head_bytes(), base=0,
                  title="P6PAK cabecera (16 B) + indice (%d x 32 B)" % len(p.entries))
    if p.errors:
        write_hexdump(os.path.join(a.outdir, "p6pak_errores.hex.txt"), p.raw, base=0,
                      title="P6PAK completo (hay errores: ver info)")
    count = 0
    for e in p.entries:
        if wanted is not None and e.index not in wanted:
            continue
        name = "%03d_type%d_id%08X.bin" % (e.index, e.type, e.id)
        out = os.path.join(a.outdir, name)
        with open(out, "wb") as f:
            f.write(e.data)
        if a.dump_bytes:
            write_hexdump(out + ".hex.txt", e.data, base=0, limit=a.dump_bytes,
                          title="entrada %d id=0x%08X type=%d flags=0x%08X off=0x%X size=%d" %
                                (e.index, e.id, e.type, e.flags, e.offset, e.size))
        print("extraida %s (%d bytes, offset 0x%X, crc %s)" %
              (out, e.size, e.offset, "OK" if e.crc_ok else "MAL"))
        count += 1
    if p.errors:
        print("AVISO: %d errores estructurales/CRC en el P6PAK (ver info)" % len(p.errors))
        return 0  # extraer es diagnostico: deja los bytes tal cual aunque el indice/CRC falle
    print("extraidas %d entradas en %s" % (count, a.outdir))
    return 0


def cmd_hexdump(a):
    with open(a.pack, "rb") as f:
        f.seek(a.offset)
        data = f.read(a.length)
    if len(data) != a.length:
        sys.exit("p6tool: rango fuera del archivo (pedidos %d, leidos %d)" % (a.length, len(data)))
    text = write_hexdump(a.out, data, base=a.offset,
                         title="%s offset=0x%X length=%d" % (a.pack, a.offset, a.length))
    if a.out:
        print("hexdump %s: %d bytes desde 0x%X" % (a.out, len(data), a.offset))
    else:
        print(text)
    return 0



# ============================================================================
# Etapa 2: parser de VIF PS2 de estadio
# Documentacion: docs/54-estadios-ps2.md (paquete de 5 bloques, contenedor, modelos
# 03 00 FF FF, V3-32 posicion, V3-16 normal, V2-16 UV, V4-8 luz, V4-16 indices con ADC),
# docs/48-vif-carga.md (cabecera 0xB0, VIF desde +0xB0, nodo +0x34, categoria +0x43,
# n.o de indices +0x10, tabla de trozos +0x24) y docs/formato-pes6-psp.md (PES-PSP):
# contenedor {n, 8, offsets[n]} rellenado a 16/32 B, envoltura 00 06 01 00 + zlib.
#
# TODO: VERIFICAR (no detallado en docs/48):
#   - layout de bits de la palabra VIF (cmd/num/imm, VN/bits) y longitudes de STMASK/STROW/
#     STCOL/MPG: se usa el lector ya validado de runtime/common/vif.c y p6_import.py;
#   - si el campo de tamano del trozo es siempre u32 en +0x00 (docs/formato-pes6-psp.md lo
#     dice para PSP y "misma cabecera" para PS2; docs/48 no lo explicita);
#   - nombres/semantica de comandos VIF distintos de STCYCL/UNPACK y V4-5 (bits=5);
#   - +0x38/+0x3C: docs/48 lo llama nodos; en modelos de estadio el importador lee ahi la
#     lista de IDs de textura (docs/54/docs/61). Se muestran en crudo sin interpretarlos.
# ============================================================================

VIF_NAMES = {
    0x00: "NOP", 0x01: "STCYCL", 0x02: "OFFSET", 0x03: "BASE", 0x04: "ITOP",
    0x05: "STMOD", 0x06: "MSKPATH3", 0x07: "MARK", 0x10: "FLUSHE", 0x11: "FLUSH",
    0x12: "FLUSHEND", 0x13: "CMD13", 0x14: "MSCAL", 0x15: "MSCALF", 0x16: "CMD16",
    0x17: "MSCNT", 0x20: "STMASK", 0x30: "STROW", 0x31: "STCOL", 0x4A: "MPG",
    0x50: "DIRECT", 0x51: "DIRECTHL",
}


class VifOp:
    __slots__ = ("offset", "word", "cmd", "name", "num", "imm", "vn", "bits", "n",
                 "addr", "usn", "cl", "wl", "data_off", "payload_size", "note")

    def __init__(self, offset, word, cmd, num, imm, cl, wl):
        self.offset = offset
        self.word = word
        self.cmd = cmd
        self.name = VIF_NAMES.get(cmd, "UNPACK" if cmd >= 0x60 else "CMD%02X" % cmd)
        self.num = num
        self.imm = imm
        self.vn = self.bits = self.n = self.addr = self.usn = None
        self.cl, self.wl = cl, wl
        self.data_off = None
        self.payload_size = 0
        self.note = ""


def parse_vif_ops(data, start, end):
    """Recorre la cadena VIF1 de [start, end). Devuelve (ops, errores, desconocidos).

    Longitudes (ver TODO de arriba; alineadas con runtime/common/vif.c y p6_import.py):
      UNPACK >=0x60: elem = VN*bits/8 (V*5 = 2 B), payload = (elem*n + 3) & ~3
      STMASK/STROW/STCOL 0x20/0x30/0x31: 16 B de payload (total 20 B)
      MPG 0x4A: (num o 256)*8 B
      resto de comandos simples: 4 B.
    """
    ops, errors, unknown = [], [], []
    p, cl, wl = start, 1, 1
    while p + 4 <= end:
        off = p
        word = struct.unpack_from("<I", data, p)[0]
        cmd = (word >> 24) & 0x7F
        num = (word >> 16) & 0xFF
        imm = word & 0xFFFF
        p += 4
        if cmd == 0x00:                         # NOP / relleno (no solo palabra 0)
            ops.append(VifOp(off, word, 0, num, imm, cl, wl))
            continue
        if cmd == 0x01:
            op = VifOp(off, word, cmd, num, imm, cl, wl)
            cl, wl = imm & 0xFF, (imm >> 8) & 0xFF
            op.cl, op.wl = cl, wl
            op.note = "CL=%d WL=%d" % (cl, wl)
            ops.append(op)
            continue
        if cmd >= 0x60:
            op = VifOp(off, word, cmd, num, imm, cl, wl)
            op.vn = ((cmd >> 2) & 3) + 1
            op.bits = {0: 32, 1: 16, 2: 8, 3: 5}[cmd & 3]
            op.n = num or 256
            op.addr = imm & 0x3FF
            op.usn = (imm >> 14) & 1
            op.cl = cl if cl > 0 else 1
            op.wl = wl if wl > 0 else 1
            elem = 2 if op.bits == 5 else (op.vn * op.bits) // 8   # V*-5: TODO: VERIFICAR
            op.payload_size = (elem * op.n + 3) & ~3
            op.data_off = p
            if p + op.payload_size > end:
                errors.append("trozo 0x%X: UNPACK 0x%X se sale del final (0x%X > 0x%X)" %
                              (start, off, p + op.payload_size, end))
                ops.append(op)
                break
            p += op.payload_size
            ops.append(op)
            continue
        if cmd in (0x20, 0x30, 0x31):
            op = VifOp(off, word, cmd, num, imm, cl, wl)
            op.payload_size = 16
            op.data_off = p
            if p + 16 > end:
                errors.append("trozo 0x%X: %s 0x%X truncado" % (start, op.name, off))
                ops.append(op)
                break
            p += 16
            ops.append(op)
            continue
        if cmd == 0x4A:
            op = VifOp(off, word, cmd, num, imm, cl, wl)
            op.payload_size = (num or 256) * 8
            op.data_off = p
            if p + op.payload_size > end:
                errors.append("trozo 0x%X: MPG 0x%X truncado" % (start, off))
                ops.append(op)
                break
            p += op.payload_size
            ops.append(op)
            continue
        if cmd in (0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x10, 0x11, 0x12, 0x13,
                   0x14, 0x15, 0x16, 0x17):
            ops.append(VifOp(off, word, cmd, num, imm, cl, wl))
            continue
        op = VifOp(off, word, cmd, num, imm, cl, wl)
        op.note = "TODO: VERIFICAR longitud de payload (0x%02X)" % cmd
        unknown.append((off, word, cmd))
        ops.append(op)
        break
    return ops, errors, unknown


def unwrap_zlib_block(blob, label="bloque"):
    """Desenvuelve 00 06 01 00 + u32 comprimido + u32 descomprimido + zlib desde +0x20
    (docs/54-estadios-ps2.md; docs/formato-pes6-psp.md). Devuelve (datos, info)."""
    if len(blob) < 0x20 or blob[:4] != b"\x00\x06\x01\x00":
        return blob, None
    comp, orig = struct.unpack_from("<II", blob, 4)
    if comp > len(blob) - 0x20:
        raise P6PakError("%s: zlib comprimido %d > disponible %d" % (label, comp, len(blob) - 0x20))
    try:
        dec = zlib.decompress(blob[0x20:0x20 + comp])
    except zlib.error as e:
        raise P6PakError("%s: zlib invalido: %s" % (label, e))
    if orig and len(dec) != orig:
        raise P6PakError("%s: zlib descomprimido %d != cabecera %d" % (label, len(dec), orig))
    return dec, (comp, orig)


def split_container(blob, label="contenedor"):
    """Contenedor {n, 8, offsets[n]} (docs/54): devuelve lista de bytes/None por ranura."""
    if len(blob) < 8:
        return None
    n, eight = struct.unpack_from("<II", blob, 0)
    if eight != 8 or n == 0 or n > 2048 or 8 + 4 * n > len(blob):
        return None
    offs = list(struct.unpack_from("<%dI" % n, blob, 8))
    nz = sorted(set(o for o in offs if o))
    if any(o < 8 + 4 * n or o >= len(blob) for o in nz):
        return None
    out = []
    for o in offs:
        if not o:
            out.append(None)
        else:
            nxt = [q for q in nz if q > o]
            out.append(blob[o:(nxt[0] if nxt else len(blob))])
    return out


def extract_ps2_models(data):
    """Devuelve [(slot, bloque_modelo, origen)] desde un bloque de modelo 03 00 FF FF,
    un paquete PS2 00 06 00 00 (5 bloques) o un contenedor de modelos de bloque 2."""
    if len(data) < 4:
        raise P6PakError("archivo demasiado corto para VIF PS2")
    if data[:4] == b"P6PK":
        raise P6PakError("es un P6PAK (guarda P6M2/P6TX, no VIF PS2); pasa el paquete PS2 de 0_text.afs")
    if data[:4] == b"\x03\x00\xff\xff":
        return [(0, data, "bloque unico")]
    if data[:4] == b"\x00\x06\x01\x00":
        dec, _ = unwrap_zlib_block(data)
        return extract_ps2_models(dec)
    if data[:4] == b"\x00\x06\x00\x00":
        body = data[0x20:]
        parts = split_container(body, "paquete 00 06 00 00")
        if not parts or len(parts) < 3:
            raise P6PakError("paquete 00 06 00 00 sin contenedor de 5 bloques valido")
        blk = parts[2]
        if blk[:4] == b"\x00\x06\x01\x00":
            blk, _ = unwrap_zlib_block(blk, "bloque 2")
        models = []
        subs = split_container(blk, "bloque 2")
        if subs is not None:
            for slot, mb in enumerate(subs):
                if not mb:
                    continue
                if mb[:4] == b"\x00\x06\x01\x00":
                    mb, _ = unwrap_zlib_block(mb, "modelo %d" % slot)
                if mb[:4] == b"\x03\x00\xff\xff":
                    models.append((slot, mb, "paquete 5 bloques"))
                else:
                    print("  AVISO: ranura %d del bloque 2 no es modelo 03 00 FF FF (magic %r)" %
                          (slot, mb[:4]))
        elif blk[:4] == b"\x03\x00\xff\xff":
            models.append((0, blk, "paquete 5 bloques"))
        else:
            raise P6PakError("bloque 2 no contiene modelos 03 00 FF FF")
        if not models:
            raise P6PakError("no se encontro ningun modelo VIF en el paquete")
        return models
    # contenedor de modelos directo (bloque 2 ya descomprimido)
    subs = split_container(data, "contenedor directo")
    if subs is not None:
        models = [(i, b, "contenedor") for i, b in enumerate(subs)
                  if b and b[:4] == b"\x03\x00\xff\xff"]
        if models:
            return models
    raise P6PakError("no reconozco el contenedor VIF PS2 (magic inicial %r)" % data[:4])


def model_chunks(m):
    """Troceado de un modelo de estadio: inicio en u32(+0x24); cada trozo empieza por su
    tamano u32 (docs/48; docs/formato-pes6-psp.md). Devuelve [(offset, tamano)]."""
    if len(m) < 0x28:
        return []
    c = struct.unpack_from("<I", m, 0x24)[0]
    out = []
    while c + 4 <= len(m):
        s = struct.unpack_from("<I", m, c)[0]
        if s == 0 or c + s > len(m):
            break
        out.append((c, s))
        c += s
    return out


def summarize_chunk(m, off, size, verbose=False):
    """Resumen de un trozo/submesh VIF de estadio. Campos de docs/48: +0x10 indices,
    +0x34 nodo, +0x43 categoria; VIF desde +0xB0."""
    ch = dict(off=off, size=size, node=None, cat=None, nidx_hdr=None, ops=0,
              unpack=Counter(), unpack_ops=Counter(), nop=0, other=Counter(),
              pos_verts=0, normals=0, uvs=0, lights=0, nidx=0, idx_unique=0,
              idx_adc=0, errors=[], unknown=[], vif_ops=[], idx_start=None)
    if size >= 0x14:
        ch["nidx_hdr"] = struct.unpack_from("<I", m, off + 0x10)[0]
    if size >= 0x38:
        ch["node"] = struct.unpack_from("<I", m, off + 0x34)[0]   # TODO: VERIFICAR tipo/uso
    if size > 0x43:
        ch["cat"] = m[off + 0x43]
    if size < 0xB0:
        ch["errors"].append("trozo de 0x%X B < cabecera VIF 0xB0" % size)
        return ch
    ops, errs, unk = parse_vif_ops(m, off + 0xB0, off + size)
    ch["ops"] = len(ops)
    ch["errors"] += errs
    ch["unknown"] += unk
    ch["vif_ops"] = ops
    for op in ops:
        if op.name == "NOP":
            ch["nop"] += 1
            continue
        if op.name == "UNPACK" and op.vn is not None:
            key = "V%d-%d" % (op.vn, op.bits)
            ch["unpack"][key] += 1
            ch["unpack_ops"][key] += op.n
        else:
            ch["other"][op.name] += 1
    # cabecera de grupo: primer UNPACK V4-16 n=2 addr=0; segunda fila [2] = inicio indices
    for op in ops:
        if (op.name == "UNPACK" and op.addr == 0 and op.vn == 4 and op.bits == 16
                and op.n == 2 and op.cl == 1 and op.wl == 1 and op.data_off is not None):
            if op.data_off + 16 <= off + size:
                row1 = struct.unpack_from("<4H", m, op.data_off + 8)
                if 0 < row1[2] < 0x400:
                    ch["idx_start"] = row1[2]
                else:
                    ch["idx_start"] = 0x40
            break
    i0 = ch["idx_start"] if ch["idx_start"] is not None else 0x40
    idx_vals = []
    for op in ops:
        if op.name != "UNPACK" or op.bits is None or op.data_off is None:
            continue
        if op.vn == 3 and op.bits == 32 and op.addr >= 4:
            ch["pos_verts"] += op.n                       # V3-32 posicion (docs/54)
        elif op.vn == 3 and op.bits == 16 and op.addr >= 4:
            ch["normals"] += op.n                          # V3-16 normal (docs/54)
        elif op.vn == 2 and op.bits == 16 and op.addr >= 4:
            ch["uvs"] += op.n                              # V2-16 UV (docs/54)
        elif op.vn == 4 and op.bits == 8 and op.n > 0:
            ch["lights"] += op.n * 4                       # V4-8 luz por trozo (docs/54)
        if op.vn == 4 and op.bits == 16 and op.usn == 1 and op.addr != 0 and op.addr >= i0:
            for j in range(op.n):
                row = struct.unpack_from("<4H", m, op.data_off + j * 8)
                for x in row:
                    idx_vals.append(x)
    ch["nidx"] = len(idx_vals)
    ch["idx_unique"] = len({x & 0x7FFF for x in idx_vals})
    ch["idx_adc"] = sum((x >> 15) & 1 for x in idx_vals)
    ch["has_geometry"] = bool(ch["pos_verts"] or ch["nidx"])
    if verbose:
        ch["op_lines"] = []
        for op in ops:
            if op.name == "NOP":
                continue
            if op.name == "UNPACK":
                ch["op_lines"].append("0x%X %s V%d-%d n=%d addr=0x%X usn=%d cl=%d wl=%d pay=%d data=0x%X" %
                                      (op.offset, op.name, op.vn, op.bits, op.n, op.addr, op.usn,
                                       op.cl, op.wl, op.payload_size, op.data_off or 0))
            else:
                ch["op_lines"].append("0x%X %-7s num=%d imm=0x%X pay=%d%s" %
                                      (op.offset, op.name, op.num, op.imm, op.payload_size,
                                       (" " + op.note) if op.note else ""))
    return ch


def cmd_vif(a):
    try:
        data = open(a.vif, "rb").read()
        models = extract_ps2_models(data)
    except Exception as e:
        sys.exit("p6tool vif: %s" % e)
    if a.model is not None:
        if a.model < 0 or a.model >= len(models):
            sys.exit("p6tool vif: --model %d fuera de rango (0..%d)" % (a.model, len(models) - 1))
        models = [models[a.model]]
    print("VIF PS2: %s (%d bytes) -> %d modelo(s)" % (a.vif, len(data), len(models)))
    hd = []
    if a.hexdump:
        hd.append("; VIF PS2 %s: %d modelo(s) seleccionados" % (a.vif, len(models)))
    tot_chunks = tot_sub = tot_pos = tot_idx = 0
    for mi, (slot, m, origin) in enumerate(models):
        chunks = model_chunks(m)
        if a.hexdump:
            hd.append("; modelo %d ranura %s origen=%s tamano=%d trozos=%d" %
                      (mi, slot, origin, len(m), len(chunks)))
            hd.append(hexdump(m, base=0))
        hdr_38 = struct.unpack_from("<II", m, 0x38) if len(m) >= 0x40 else (0, 0)
        print("modelo %d: ranura=%s origen=%s tamano=%d cabecera=%r inicio_trozos=0x%X "
              "n_trozos=%d +0x38/+0x3C=%d/0x%X (TODO: VERIFICAR nodos vs IDs textura)" %
              (mi, slot, origin, len(m), m[:4].hex(),
               struct.unpack_from("<I", m, 0x24)[0] if len(m) >= 0x28 else 0,
               len(chunks), hdr_38[0], hdr_38[1]))
        sub_count = 0
        m_pos = m_idx = 0
        m_err = 0
        for ci, (off, size) in enumerate(chunks):
            ch = summarize_chunk(m, off, size, verbose=a.verbose)
            if ch["has_geometry"]:
                sub_count += 1
                m_pos += ch["pos_verts"]
                m_idx += ch["nidx"]
            m_err += len(ch["errors"]) + len(ch["unknown"])
            unpack_str = ",".join("%s:%d" % (k, v) for k, v in sorted(ch["unpack"].items())) or "-"
            print("  trozo %3d off=0x%06X size=%5d node=%s cat=%s nidx_hdr=%s submesh=%s "
                  "unpack=[%s] pos=%d nor=%d uv=%d luz=%d idx=%d uniq=%d adc=%d err=%d unk=%d" %
                  (ci, off, size, ("0x%X" % ch["node"]) if ch["node"] is not None else "?",
                   ("0x%02X" % ch["cat"]) if ch["cat"] is not None else "?",
                   ch["nidx_hdr"], "SI" if ch["has_geometry"] else "no", unpack_str,
                   ch["pos_verts"], ch["normals"], ch["uvs"], ch["lights"],
                   ch["nidx"], ch["idx_unique"], ch["idx_adc"],
                   len(ch["errors"]), len(ch["unknown"])))
            for e in ch["errors"]:
                print("      ERROR: " + e)
            if a.verbose:
                for ln in ch.get("op_lines", [])[:a.max_ops]:
                    print("      " + ln)
                if len(ch.get("op_lines", [])) > a.max_ops:
                    print("      ... (%d comandos mas)" % (len(ch["op_lines"]) - a.max_ops))
        print("  resumen modelo %d: trozos=%d submeshes=%d pos_vertices=%d indices=%d errores=%d" %
              (mi, len(chunks), sub_count, m_pos, m_idx, m_err))
        tot_chunks += len(chunks)
        tot_sub += sub_count
        tot_pos += m_pos
        tot_idx += m_idx
    print("TOTAL: modelos=%d trozos=%d submeshes=%d pos_vertices=%d indices=%d" %
          (len(models), tot_chunks, tot_sub, tot_pos, tot_idx))
    if a.hexdump:
        with open(a.hexdump, "w", encoding="utf-8") as f:
            f.write("\n".join(hd) + "\n")
        print("hexdump: %s (%d modelo(s))" % (a.hexdump, len(models)))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sp = ap.add_subparsers(dest="cmd", required=True)
    s = sp.add_parser("info", help="resume cabecera, indice, CRC y errores del P6PAK")
    s.add_argument("pack")
    s.add_argument("--hexdump", metavar="FILE", help="escribe hex dump (por defecto del archivo completo, o de --start/--length)")
    s.add_argument("--start", type=lambda x: int(x, 0), default=None, help="offset inicial para --hexdump")
    s.add_argument("--length", type=lambda x: int(x, 0), default=None, help="bytes para --hexdump")
    s.set_defaults(fn=cmd_info)
    s = sp.add_parser("extract", help="extrae las entradas y genera hex dump de cabecera/indice")
    s.add_argument("pack")
    s.add_argument("outdir")
    s.add_argument("--entries", help="lista de indices (p. ej. 0,2,5); por defecto todas")
    s.add_argument("--dump-bytes", type=int, default=0, metavar="N", help="escribe <entrada>.hex.txt con los primeros N bytes")
    s.set_defaults(fn=cmd_extract)
    s = sp.add_parser("hexdump", help="hex dump de un rango de bytes del P6PAK")
    s.add_argument("pack")
    s.add_argument("offset", type=lambda x: int(x, 0))
    s.add_argument("length", type=lambda x: int(x, 0))
    s.add_argument("--out", "-o", help="archivo de salida (si falta, stdout)")
    s.set_defaults(fn=cmd_hexdump)
    s = sp.add_parser("vif", help="etapa 2: parsea y resume VIF PS2 de un estadio")
    s.add_argument("vif", help="bloque de modelo 03 00 FF FF, paquete PS2 00 06 00 00 o bloque 2")
    s.add_argument("--model", type=int, default=None, help="indice de modelo dentro del archivo")
    s.add_argument("--hexdump", metavar="FILE", help="escribe hex dump de los bloques de modelo seleccionados")
    s.add_argument("--verbose", action="store_true", help="lista los comandos VIF de cada trozo")
    s.add_argument("--max-ops", type=int, default=40, help="maximo de comandos por trozo con --verbose")
    s.set_defaults(fn=cmd_vif)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
