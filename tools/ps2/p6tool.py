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
  p6tool.py geom ARCHIVO [--model N] [--skip-sky] [--obj FILE] [--y-up] [--verbose]
  p6tool.py p6m2 ARCHIVO SALIDA.p6m2 [--model N] [--skip-sky] [--slot N]

Etapa 1 lee la cabecera y el indice P6PAK (campos documentados) y extrae los datos tal
cual. Etapa 2 parsea los bloques VIF PS2 de un estadio (paquete de 5 bloques de docs/54,
contenedor de modelos o un bloque de modelo 03 00 FF FF) y resume modelos, trozos,
submeshes y comandos VIF, con hex dump formateado opcional. Etapa 3 reconstruye la
geometria (posiciones /16, normales /4096, UV u16 /4096, indices ADC y paridad de tira),
conserva partes por modelo/trozo, valida conteos/bbox/indices y exporta OBJ opcional.
Etapa 4 escribe el binario P6M2 v1 (docs/56-formato-p6pak.md) a partir de esa geometria:
cabecera de 32 B, vertices de 48 B, indices u32 y secciones de 32 B.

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



# ============================================================================
# Etapa 3: reconstruccion de geometria desde VIF PS2 de estadio
# Escala/ejes/UV segun docs/54-estadios-ps2.md, docs/56-formato-p6pak.md y
# docs/59-herramientas-modelos-p6m.md:
#   posicion V3-32: entero con signo / 16.0 (unidades del juego; Y negativa hacia arriba)
#   normal   V3-16: entero con signo / 4096.0 (se invierte Y como el importador actual;
#                   TODO: VERIFICAR signo Y, docs/56 solo dice /4096)
#   UV       V2-16: u16 / 4096.0 (4096 = 1.0; p6_import no resta 0x8000;
#                   TODO: VERIFICAR la nota "0x8000 + u/v" de docs/54)
#   luz      V4-8 : media de la tabla x2 por trozo (R y alfa); si todos los RGB son 0 o
#                   todas las alfas 0 => flags=1 overlay/sombra (docs/62)
#   indices  V4-16 unsigned: cada u16 es direccion de vertice; bit 15 = ADC (1 = no
#                   dibuja el triangulo que acaba en ese vertice; la tira sigue; docs/48/54)
#   winding: paridad global de la tira (j impar invierte b,c; docs/54/docs/48). En campo
#                   (ranuras 1,4,5,6) docs/54 menciona "giro del suelo"; TODO: VERIFICAR si
#                   hace falta reorientar en P6M2/GE; aqui se conserva la paridad de PS2.
#   +0x34: indice en la lista de ids de textura del modelo (docs/61); +0x38/+0x3C:
#                   numero/offset de esa lista; +0x43: categoria (docs/48).
# ============================================================================

class Vertex:
    __slots__ = ("pos", "normal", "uv", "rgba", "src")

    def __init__(self, pos, normal, uv, rgba, src):
        self.pos = pos
        self.normal = normal
        self.uv = uv
        self.rgba = rgba
        self.src = src                 # (modelo, trozo, direccion VU1)


class Part:
    __slots__ = ("model_index", "model_slot", "chunk_index", "chunk_off", "chunk_size",
                 "cat", "tex_index", "tex_id", "flags", "src34", "src40", "indices",
                 "triangles", "raw_idx_count", "raw_pos_count", "skipped_adc",
                 "skipped_degenerate", "skipped_missing", "overlay",
                 "first_index", "index_count")

    def __init__(self):
        self.indices = []
        self.triangles = []
        self.skipped_adc = self.skipped_degenerate = self.skipped_missing = 0
        self.raw_idx_count = self.raw_pos_count = 0
        self.overlay = False
        self.first_index = self.index_count = 0


def _read_unpack_signed(m, op, fmt_char, ncomp):
    step = ncomp * struct.calcsize("<" + fmt_char)
    return [struct.unpack_from("<%d%s" % (ncomp, fmt_char), m, op.data_off + i * step)
            for i in range(op.n)]


def _raw_chunk_geometry(m, off, size):
    """Extrae mapas crudos de un trozo de estadio: pos/normal/uv por direccion VU1,
    indices (direccion, adc), colores V4-8 y contadores de error."""
    ops, errs, unk = parse_vif_ops(m, off + 0xB0, off + size)
    pos, nor, uv, colors = {}, {}, {}, []
    idx = []
    errors = list(errs) + ["comando VIF desconocido 0x%02X en 0x%X" % (c, o) for o, _, c in unk]
    i0 = 100                         # fallback de p6_import.py; normalmente lo da la cabecera
    for op in ops:
        if (op.name == "UNPACK" and op.vn == 4 and op.bits == 16 and op.n == 2 and
                op.addr == 0 and op.cl == 1 and op.wl == 1 and op.data_off is not None):
            if op.data_off + 16 <= off + size:
                row1 = struct.unpack_from("<4H", m, op.data_off + 8)
                if 0 < row1[2] < 0x400:
                    i0 = row1[2]
            break
    for op in ops:
        if op.name != "UNPACK" or op.data_off is None or op.bits is None:
            continue
        if op.vn == 3 and op.bits == 32 and op.addr >= 4:              # V3-32 posicion
            for i in range(op.n):
                if op.data_off + 12 * i + 12 > off + size:
                    errors.append("V3-32 de 0x%X truncado" % op.offset); break
                pos[op.addr + 4 * i] = struct.unpack_from("<3i", m, op.data_off + 12 * i)
        elif op.vn == 3 and op.bits == 16 and op.addr >= 4:           # V3-16 normal
            for i in range(op.n):
                if op.data_off + 6 * i + 6 > off + size:
                    errors.append("V3-16 de 0x%X truncado" % op.offset); break
                nor[op.addr + 4 * i] = struct.unpack_from("<3h", m, op.data_off + 6 * i)
        elif op.vn == 2 and op.bits == 16 and op.addr >= 4:           # V2-16 UV
            for i in range(op.n):
                if op.data_off + 4 * i + 4 > off + size:
                    errors.append("V2-16 de 0x%X truncado" % op.offset); break
                uv[op.addr + 4 * i] = struct.unpack_from("<2H", m, op.data_off + 4 * i)
        elif op.vn == 4 and op.bits == 8 and op.n > 0:                # V4-8 luz
            for i in range(op.n):
                if op.data_off + 4 * i + 4 > off + size:
                    errors.append("V4-8 de 0x%X truncado" % op.offset); break
                colors.append(tuple(m[op.data_off + 4 * i:op.data_off + 4 * i + 4]))
        if (op.vn == 4 and op.bits == 16 and op.usn == 1 and op.addr != 0 and op.addr >= i0):
            for i in range(op.n):
                if op.data_off + 8 * i + 8 > off + size:
                    errors.append("V4-16 indices de 0x%X truncado" % op.offset); break
                for x in struct.unpack_from("<4H", m, op.data_off + 8 * i):
                    idx.append((x & 0x7FFF, (x >> 15) & 1))
    return pos, nor, uv, idx, colors, errors


def _triangulate_stadium(pos, uv, idx):
    """Triangle strip PS2 -> lista de triangulos (paridad j y ADC, docs/48/54), filtrando
    degenerados/vertices sin posicion o UV como el importador. Devuelve (tris, stats)."""
    tris = []
    st = dict(adc=0, deg=0, missing=0)
    n = len(idx)
    for j in range(2, n):
        if idx[j][1]:
            st["adc"] += 1
            continue
        a, b, c = idx[j - 2][0], idx[j - 1][0], idx[j][0]
        if a == b or b == c or a == c:
            st["deg"] += 1
            continue
        if any(k not in pos or (k + 3) not in uv for k in (a, b, c)):
            st["missing"] += 1
            continue
        A, B, C = pos[a], pos[b], pos[c]
        if A == B or B == C or A == C:
            st["deg"] += 1
            continue
        u = (B[0] - A[0], B[1] - A[1], B[2] - A[2])
        v = (C[0] - A[0], C[1] - A[1], C[2] - A[2])
        cr = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if cr == (0, 0, 0):
            st["deg"] += 1
            continue
        if j & 1:
            b, c = c, b
        tris.append((a, b, c))
    return tris, st


def reconstruct_stadium(data, model_filter=None, skip_sky=False):
    """Reconstruye geometria de todos los modelos seleccionados de un VIF PS2 de estadio.
    Devuelve dict con vertices, parts, models, triangles (globales), sections y stats.
    skip_sky omite el primer modelo si su ranura es 0 (modelo de cielo, docs/58/62)."""
    models = extract_ps2_models(data)
    if skip_sky and models and models[0][0] == 0:
        models = models[1:]
    if model_filter is not None:
        if model_filter < 0 or model_filter >= len(models):
            raise P6PakError("--model %d fuera de rango (0..%d)" % (model_filter, len(models) - 1))
        models = [models[model_filter]]
    geom = dict(path="", vertices=[], parts=[], triangles=[], models=[], sections=[],
                stats=dict(chunks=0, submeshes=0, empty_chunks=0, vertices=0, triangles=0,
                           adc=0, degenerate=0, missing=0, errors=0, overlay_parts=0),
                bbox=None)
    vmap = {}
    all_ids = []
    for mi, (slot, m, origin) in enumerate(models):
        minf = dict(slot=slot, origin=origin, size=len(m), chunks=0, parts=0,
                    vertices=0, triangles=0, bbox=None, errors=0)
        chunks = model_chunks(m)
        cnt, toff = struct.unpack_from("<II", m, 0x38) if len(m) >= 0x40 else (0, 0)
        ids = (list(struct.unpack_from("<%dI" % cnt, m, toff))
               if 0 < cnt < 256 and toff + 4 * cnt <= len(m) else [])
        for ci, (off, size) in enumerate(chunks):
            minf["chunks"] += 1
            geom["stats"]["chunks"] += 1
            if size < 0xB0:
                geom["stats"]["errors"] += 1; minf["errors"] += 1
                continue
            pos, nor, uv, idx, colors, errs = _raw_chunk_geometry(m, off, size)
            geom["stats"]["errors"] += len(errs); minf["errors"] += len(errs)
            tris, tst = _triangulate_stadium(pos, uv, idx)
            geom["stats"]["adc"] += tst["adc"]
            geom["stats"]["degenerate"] += tst["deg"]
            geom["stats"]["missing"] += tst["missing"]
            # luz media x2 (R y alfa) y overlay/flag de sombra (docs/62)
            luz = None
            overlay = False
            if colors:
                g = min(255, int(round(2 * sum(c[0] for c in colors) / len(colors))))
                a = min(255, int(round(2 * sum(c[3] for c in colors) / len(colors))))
                luz = (g, g, g, a)
                overlay = (all((c[0] | c[1] | c[2]) == 0 for c in colors) or
                           all(c[3] == 0 for c in colors))
            if not tris:
                geom["stats"]["empty_chunks"] += 1
                continue
            tex_idx = struct.unpack_from("<I", m, off + 0x34)[0]
            tex_id = ids[tex_idx] if tex_idx < len(ids) else 0
            cat = m[off + 0x43]
            part = Part()
            part.model_index = mi
            part.model_slot = slot
            part.chunk_index = ci
            part.chunk_off = off
            part.chunk_size = size
            part.cat = cat
            part.tex_index = tex_idx
            part.tex_id = tex_id
            part.src34 = tex_idx
            part.src40 = struct.unpack_from("<I", m, off + 0x40)[0] if off + 0x44 <= len(m) else 0
            part.overlay = overlay
            part.flags = 1 if overlay else 0
            part.raw_idx_count = len(idx)
            part.raw_pos_count = len(pos)
            part.skipped_adc = tst["adc"]
            part.skipped_degenerate = tst["deg"]
            part.skipped_missing = tst["missing"]
            part_first = len(all_ids)
            rgba = luz or (255, 255, 255, 255)
            for a, b, c in tris:
                gtri = []
                for k in (a, b, c):
                    key = (mi, ci, k)
                    vi = vmap.get(key)
                    if vi is None:
                        p = pos[k]
                        nrm = nor.get(k + 1, (0, 0, 0))
                        u_, v_ = uv[k + 3]
                        vert = Vertex(
                            (p[0] / 16.0, p[1] / 16.0, p[2] / 16.0),
                            (nrm[0] / 4096.0, -nrm[1] / 4096.0, nrm[2] / 4096.0),
                            ((u_ & 0xFFFF) / 4096.0, (v_ & 0xFFFF) / 4096.0),
                            rgba, key)
                        vi = len(geom["vertices"])
                        geom["vertices"].append(vert)
                        vmap[key] = vi
                        minf["vertices"] += 1
                    gtri.append(vi)
                    part.indices.append(vi)
                    all_ids.append(vi)
                part.triangles.append(tuple(gtri))
                geom["triangles"].append(tuple(gtri))
                minf["triangles"] += 1
            part.first_index = part_first
            part.index_count = len(part.indices)
            geom["parts"].append(part)
            minf["parts"] += 1
            geom["stats"]["submeshes"] += 1
            if overlay:
                geom["stats"]["overlay_parts"] += 1
            geom["sections"].append(dict(
                model_index=mi, model_slot=slot, chunk_index=ci, cat=cat,
                tex_index=tex_idx, tex_id=tex_id, first_index=part_first,
                index_count=part.index_count, flags=part.flags,
                src34=part.src34, src40=part.src40))
        geom["models"].append(minf)
    geom["indices"] = all_ids
    geom["stats"]["vertices"] = len(geom["vertices"])
    geom["stats"]["triangles"] = len(geom["triangles"])
    geom["bbox"] = bbox_of_vertices(geom["vertices"])
    validate_geometry(geom)
    return geom


def bbox_of_vertices(verts):
    if not verts:
        return None
    xs = [v.pos[0] for v in verts]
    ys = [v.pos[1] for v in verts]
    zs = [v.pos[2] for v in verts]
    return (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs))


def validate_geometry(geom):
    """Valida indices en rango (assert), finitud, conteos y bbox; rellena stats."""
    import math
    nv = len(geom["vertices"])
    ntri = 0
    used = set()
    for p in geom["parts"]:
        # coherencia parte <-> indices globales
        assert 0 <= p.first_index <= len(geom["indices"])
        assert p.first_index + p.index_count <= len(geom["indices"])
        assert len(p.indices) == p.index_count
        assert len(p.triangles) * 3 == p.index_count
        assert geom["indices"][p.first_index:p.first_index + p.index_count] == p.indices
        for t in p.triangles:
            assert len(t) == 3
            for idx in t:
                assert isinstance(idx, int) and 0 <= idx < nv, \
                    "indice %r fuera de rango (0..%d)" % (idx, nv - 1)
                used.add(idx)
            ntri += 1
    assert ntri == len(geom["triangles"]) == geom["stats"]["triangles"]
    for i, v in enumerate(geom["vertices"]):
        if not all(math.isfinite(x) for x in v.pos + v.normal + v.uv):
            geom["stats"]["errors"] += 1
            raise AssertionError("vertice %d con NaN/Inf" % i)
    geom["stats"]["used_vertices"] = len(used)
    geom["stats"]["triangles"] = ntri
    geom["bbox"] = bbox_of_vertices([geom["vertices"][i] for i in sorted(used)])
    for mi, inf in enumerate(geom["models"]):
        vs = [geom["vertices"][i] for p in geom["parts"] if p.model_index == mi for i in set(p.indices)]
        inf["bbox"] = bbox_of_vertices(vs)
    return geom


def write_obj_geometry(geom, path, y_up=False):
    """Exporta la geometria reconstruida a OBJ (partes como o/g, 1-based)."""
    def conv_pos(p):
        return (p[0], -p[1], p[2]) if y_up else p
    def conv_nor(n):
        return (n[0], -n[1], n[2]) if y_up else n
    lines = []
    lines.append("# p6tool geom: %d vertices, %d triangulos, %d partes%s" % (
        len(geom["vertices"]), len(geom["triangles"]), len(geom["parts"]),
        " (Y invertida para visor)" if y_up else " (coordenadas juego Y negativa arriba)"))
    for v in geom["vertices"]:
        p, n, t = conv_pos(v.pos), conv_nor(v.normal), v.uv
        lines.append("v %.6f %.6f %.6f" % p)
        lines.append("vt %.6f %.6f" % t)
        lines.append("vn %.6f %.6f %.6f" % n)
    for p in geom["parts"]:
        lines.append("o model%02d_chunk%03d_tex%04X" % (p.model_slot, p.chunk_index, p.tex_id))
        lines.append("g model%02d_chunk%03d_cat%02X_tex%04X" %
                     (p.model_slot, p.chunk_index, p.cat, p.tex_id))
        for t in p.triangles:
            a, b, c = (t[0] + 1, t[1] + 1, t[2] + 1)
            if y_up:
                b, c = c, b
            lines.append("f %d/%d/%d %d/%d/%d %d/%d/%d" %
                         (a, a, a, b, b, b, c, c, c))
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return len(lines)


def cmd_geom(a):
    try:
        data = open(a.vif, "rb").read()
        geom = reconstruct_stadium(data, a.model, skip_sky=a.skip_sky)
    except Exception as e:
        sys.exit("p6tool geom: %s" % e)
    st = geom["stats"]
    for mi, inf in enumerate(geom["models"]):
        bb = inf["bbox"]
        print("modelo %d: ranura=%s origen=%s tamano=%d trozos=%d submeshes=%d "
              "vertices=%d triangulos=%d bbox=%s errores=%d" %
              (mi, inf["slot"], inf["origin"], inf["size"], inf["chunks"], inf["parts"],
               inf["vertices"], inf["triangles"],
               ("(%.2f..%.2f, %.2f..%.2f, %.2f..%.2f)" % bb) if bb else "-",
               inf["errors"]))
    if a.verbose:
        for p in geom["parts"]:
            print("  parte modelo=%d ranura=%s trozo=%d off=0x%X size=%d cat=0x%02X "
                  "tex=0x%04X idx34=%d flags=%d indices=%d triangulos=%d "
                  "adc_skip=%d deg_skip=%d miss_skip=%d" %
                  (p.model_index, p.model_slot, p.chunk_index, p.chunk_off, p.chunk_size,
                   p.cat, p.tex_id, p.tex_index, p.flags, p.index_count,
                   len(p.triangles), p.skipped_adc, p.skipped_degenerate, p.skipped_missing))
    bb = geom["bbox"]
    print("TOTAL: modelos=%d partes=%d vertices=%d (usados=%d) triangulos=%d "
          "bbox=(%.3f..%.3f, %.3f..%.3f, %.3f..%.3f)" %
          (len(geom["models"]), len(geom["parts"]), st["vertices"], st["used_vertices"],
           st["triangles"], bb[0], bb[1], bb[2], bb[3], bb[4], bb[5]) if bb else
          "TOTAL: modelos=%d partes=0 vertices=0 triangulos=0" % len(geom["models"]))
    print("validacion: OK (indices en rango, sin NaN/Inf); "
          "chunks=%d submeshes=%d vacios=%d adc_skip=%d degenerados=%d faltan_datos=%d "
          "overlay=%d errores_vif=%d" %
          (st["chunks"], st["submeshes"], st["empty_chunks"], st["adc"],
           st["degenerate"], st["missing"], st["overlay_parts"], st["errors"]))
    if a.obj:
        n = write_obj_geometry(geom, a.obj, y_up=a.y_up)
        print("OBJ: %s (%d lineas, %d triangulos)" % (a.obj, n, st["triangles"]))
    return 0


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



# ============================================================================
# Etapa 4: escritor binario P6M2 v1 (docs/56-formato-p6pak.md)
#   Cabecera 32 B: "P6M2" u32 version=1 u32 nverts u32 ntris u32 nsec
#                  u32 flags u32 nbones u32 reservado
#   Vertices nverts*48 B: pos3f normal3f uv2f rgba4B joints4B weights4B pad4B
#     (joints=(0,0,0,0), weights=(255,0,0,0) rigido en 0, pad=0; como p6_import.py)
#   Indices ntris*3*u32
#   Secciones nsec*32 B (8*u32): node, cat, tex_id, first_index, index_count,
#     flags, src34, src40
#   tex_id usa la convencion de IDs de docs/56: (1<<24) | id_textura_ps2 (tipo 1=P6TX).
#   node = ranura de estadio indicada por --slot (por defecto 8, modelo principal),
#     igual que p6_import.mesh_from_models; el contenedor conserva su ranura en Stage3.
# ============================================================================

def build_p6m2(geom, slot=8):
    """Serializa la geometria de Stage3 a bytes P6M2 v1 y valida el resultado."""
    verts = geom["vertices"]
    indices = geom["indices"]
    nv = len(verts)
    nt = len(geom["triangles"])
    parts = geom["parts"]
    ns = len(parts)
    if len(indices) != nt * 3:
        raise P6PakError("indices=%d != 3*triangulos=%d" % (len(indices), nt * 3))
    if nv > 0xFFFFFFFF or nt > 0xFFFFFFFF or ns > 0xFFFFFFFF:
        raise P6PakError("conteos P6M2 fuera de u32")
    out = bytearray(b"P6M2" + struct.pack("<7I", 1, nv, nt, ns, 0, 0, 0))
    # vertices: 48 B cada uno
    for v in verts:
        p, n, t = v.pos, v.normal, v.uv
        r, g, b, a = v.rgba
        # <8f = 32 B + 4*4 B = 48 B (rgba, joints, weights, pad)
        out += struct.pack("<8f4B4B4B4B",
                           p[0], p[1], p[2], n[0], n[1], n[2], t[0], t[1],
                           r & 255, g & 255, b & 255, a & 255,
                           0, 0, 0, 0,          # joints: rigido
                           255, 0, 0, 0,        # weights: rigido en 0
                           0, 0, 0, 0)          # pad
    # indices u32
    for i, vi in enumerate(indices):
        assert 0 <= vi < nv, "indice %d (pos %d) fuera de rango 0..%d" % (vi, i, nv - 1)
    out += struct.pack("<%dI" % len(indices), *indices)
    # secciones 32 B
    for k, part in enumerate(parts):
        ti = part.first_index
        ic = part.index_count
        if ti + ic > len(indices) or ic % 3 != 0:
            raise P6PakError("seccion %d con first=%d count=%d invalidos" % (k, ti, ic))
        tex_id = (1 << 24) | (part.tex_id & 0x00FFFFFF)
        out += struct.pack("<8I", slot & 0xFFFFFFFF, part.cat & 0xFFFFFFFF, tex_id,
                           ti & 0xFFFFFFFF, ic & 0xFFFFFFFF, part.flags & 0xFFFFFFFF,
                           part.src34 & 0xFFFFFFFF, part.src40 & 0xFFFFFFFF)
    # relectura/validacion del binario producido
    validate_p6m2_bytes(bytes(out))
    return bytes(out)


def validate_p6m2_bytes(blob):
    """Comprueba cabecera, tamanos, indices en rango y secciones del P6M2 producido."""
    if len(blob) < 32 or blob[:4] != b"P6M2":
        raise P6PakError("P6M2 sin cabecera/magic")
    ver, nv, nt, ns, flags, nbones, res = struct.unpack_from("<7I", blob, 4)
    if ver != 1:
        raise P6PakError("P6M2 version=%d != 1" % ver)
    need = 32 + nv * 48 + nt * 12 + ns * 32
    if len(blob) != need:
        raise P6PakError("P6M2 tamano %d != esperado %d" % (len(blob), need))
    off_idx = 32 + nv * 48
    ind = struct.unpack_from("<%dI" % (nt * 3), blob, off_idx) if nt else ()
    for k, vi in enumerate(ind):
        assert 0 <= vi < nv, "P6M2 indice %d fuera de rango 0..%d" % (vi, nv - 1)
    off_sec = off_idx + nt * 12
    for i in range(ns):
        node, cat, tex, first, count, fl, s34, s40 = struct.unpack_from("<8I", blob, off_sec + 32 * i)
        assert first + count <= nt * 3, "seccion %d fuera de indices" % i
        assert count % 3 == 0, "seccion %d count no multiplo de 3" % i
    return dict(version=ver, nverts=nv, ntris=nt, nsec=ns, flags=flags, nbones=nbones,
                reserved=res, bytes=len(blob))


def cmd_p6m2(a):
    try:
        data = open(a.vif, "rb").read()
        geom = reconstruct_stadium(data, a.model, skip_sky=a.skip_sky)
        blob = build_p6m2(geom, slot=a.slot)
        info = validate_p6m2_bytes(blob)
    except Exception as e:
        sys.exit("p6tool p6m2: %s" % e)
    with open(a.output, "wb") as f:
        f.write(blob)
    print("P6M2 escrito %s: %d bytes, version=%d nverts=%d ntris=%d nsec=%d "
          "flags=%d nbones=%d reservado=0x%X" %
          (a.output, info["bytes"], info["version"], info["nverts"], info["ntris"],
           info["nsec"], info["flags"], info["nbones"], info["reserved"]))
    bb = geom["bbox"]
    if bb:
        print("bbox=(%.3f..%.3f, %.3f..%.3f, %.3f..%.3f) partes=%d (ranura P6M2=%d)" %
              (bb[0], bb[1], bb[2], bb[3], bb[4], bb[5], len(geom["parts"]), a.slot))
    print("validacion P6M2: OK (cabecera, tamano, indices en rango y secciones)")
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
    s = sp.add_parser("geom", help="etapa 3: reconstruye geometria VIF PS2, valida y exporta OBJ")
    s.add_argument("vif", help="bloque de modelo 03 00 FF FF, paquete PS2 00 06 00 00 o bloque 2")
    s.add_argument("--model", type=int, default=None, help="indice de modelo dentro del archivo")
    s.add_argument("--skip-sky", action="store_true", help="omite el modelo 0 de cielo si ranura=0")
    s.add_argument("--obj", metavar="FILE", help="exporta OBJ de comprobacion")
    s.add_argument("--y-up", action="store_true", help="invierte Y (pos/normal/caras) para visores OBJ")
    s.add_argument("--verbose", action="store_true", help="resume cada parte/submesh")
    s.set_defaults(fn=cmd_geom)
    s = sp.add_parser("p6m2", help="etapa 4: escribe el binario P6M2 v1 (docs/56)")
    s.add_argument("vif", help="bloque de modelo 03 00 FF FF, paquete PS2 00 06 00 00 o bloque 2")
    s.add_argument("output", help="salida .p6m2 (binario P6M2 v1)")
    s.add_argument("--model", type=int, default=None, help="indice de modelo dentro del archivo")
    s.add_argument("--skip-sky", action="store_true", help="omite el modelo 0 de cielo si ranura=0")
    s.add_argument("--slot", type=int, default=8, help="campo node de las secciones (ranura de estadio; por defecto 8)")
    s.set_defaults(fn=cmd_p6m2)
    a = ap.parse_args()
    sys.exit(a.fn(a))


if __name__ == "__main__":
    main()
