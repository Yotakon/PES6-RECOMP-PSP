#!/usr/bin/env python3
"""Desensamblador del microcodigo del VU1/VU0 de PS2 (64 bits por instruccion).

Basado en las tablas de PCSX2 (`pcsx2/DebugTools/DisVUmicro.h`, `DisVUops.h` y
`DisVU1Micro.cpp`): misma decodificacion de opcode, registros, mascaras e inmediatos.

Cada instruccion de la memoria del VU son dos palabras de 32 bits que se ejecutan en
paralelo: la **upper** (opcode en los 6 bits bajos, mascara xyzw en 21..24, flags en
25..31) y la **lower** (opcode en los 7 bits altos, sub-opcodes en los 6 bajos).

Uso:
  vudisasm.py <fichero> [--off 0x...] [--len N] [--pc 0] [--lower-first] [--upper-only]
  vudisasm.py <fichero> --scan [--len N]     # puntua ventanas: busca el microprograma
  vudisasm.py --selftest

El orden en memoria es el que usa el juego: `--lower-first` para ficheros con la lower
palabra primero (por defecto se supone upper primero; usa --scan para decidirlo).
"""
import argparse
import struct
import sys

VF = ["vf%02d" % i for i in range(32)]
VI = ["vi%02d" % i for i in range(16)]
ACC = "ACC"

# --- tablas de PCSX2 (MicroU / _UPPER_FD_*) --------------------------------------------
MICRO_U = (
    [("ADD", c) for c in "xyzw"] + [("SUB", c) for c in "xyzw"] +
    [("MADD", c) for c in "xyzw"] + [("MSUB", c) for c in "xyzw"] +
    [("MAX", c) for c in "xyzw"] + [("MINI", c) for c in "xyzw"] +
    [("MUL", c) for c in "xyzw"] +
    [("MULq", None), ("MAXi", None), ("MULi", None), ("MINIi", None)] +
    [("ADDq", None), ("MADDq", None), ("ADDi", None), ("MADDi", None),
     ("SUBq", None), ("MSUBq", None), ("SUBi", None), ("MSUBi", None),
     ("ADD", None), ("MADD", None), ("MUL", None), ("MAX", None),
     ("SUB", None), ("MSUB", None), ("OPMSUB", None), ("MINI", None)] +
    [None] * 4 + [None] * 4 + [None] * 4 +
    [("FD_00", None), ("FD_01", None), ("FD_10", None), ("FD_11", None)]
)

UPPER_FD = {
    "FD_00": ["ADDAx", "SUBx", "MADDAx", "MSUBAx", "ITOF0", "FTOI0", "MULAx", "MULAq",
              "ADDAq", "SUBAq", "ADDA", "SUBA"] + [None] * 20,
    "FD_01": ["ADDAy", "SUBy", "MADDAy", "MSUBAy", "ITOF4", "FTOI4", "MULAy", "ABS",
              "MADDAq", "MSUBAq", "MADDA", "MSUBA"] + [None] * 20,
    "FD_10": ["ADDAz", "SUBz", "MADDAz", "MSUBAz", "ITOF12", "FTOI12", "MULAz", "MULAi",
              "ADDAi", "SUBAi", "MULA", "OPMULA"] + [None] * 20,
    "FD_11": ["ADDAw", "SUBw", "MADDAw", "MSUBAw", "ITOF15", "FTOI15", "MULAw", "CLIP",
              "MADDAi", "MSUBAi", None, "NOP"] + [None] * 20,
}

# --- lower ---------------------------------------------------------------------------
MICRO_L = [None] * 128
for _i, _n in ((0, "LQ"), (1, "SQ"), (4, "ILW"), (5, "ISW"), (8, "IADDIU"), (9, "ISUBIU"),
               (16, "FCEQ"), (17, "FCSET"), (18, "FCAND"), (19, "FCOR"),
               (20, "FSEQ"), (21, "FSSET"), (22, "FSAND"), (23, "FSOR"),
               (24, "FMEQ"), (26, "FMAND"), (27, "FMOR"), (28, "FCGET"),
               (32, "B"), (33, "BAL"), (36, "JR"), (37, "JALR"),
               (40, "IBEQ"), (41, "IBNE"), (44, "IBLTZ"), (45, "IBGTZ"),
               (46, "IBLEZ"), (47, "IBGEZ"), (64, "LOWEROP")):
    MICRO_L[_i] = _n

LOWEROP = [None] * 64
for _i, _n in ((0x30, "IADD"), (0x31, "ISUB"), (0x32, "IADDI"), (0x34, "IAND"),
               (0x35, "IOR"), (0x3C, "T3_00"), (0x3D, "T3_01"), (0x3E, "T3_10"), (0x3F, "T3_11")):
    LOWEROP[_i] = _n

T3 = {
    "T3_00": [None] * 12 + ["MOVE", "LQI", "DIV", "MTIR", "RNEXT", None, None, None,
                            None, None, None, None, None, "MFP", "XTOP", "XGKICK",
                            "ESADD", "EATANxy", "ESQRT", "ESIN"],
    "T3_01": [None] * 12 + ["MR32", "SQI", "SQRT", "MFIR", "RGET", None, None, None,
                            None, None, None, None, None, None, "XITOP", None,
                            "ERSADD", "EATANxz", "ERSQRT", "EATAN"],
    "T3_10": [None] * 12 + [None, "LQD", "RSQRT", "ILWR", "RINIT", None, None, None,
                            None, None, None, None, None, None, None, None,
                            "ELENG", "ESUM", "ERCPR", "EEXP"],
    "T3_11": [None] * 12 + [None, "SQD", "WAITQ", "ISWR", "RXOR", None, None, None,
                            None, None, None, None, None, None, None, None,
                            "ERLENG", None, "WAITP", None],
}

BAD = "*** bad op ***"


def _imm5(c):
    v = (c >> 6) & 0xF
    return v - 16 if v & 8 else v


def _imm11(c):
    v = c & 0x7FF
    return v - 0x800 if v & 0x400 else v


def _imm15(c):
    return ((c >> 10) & 0x7800) | (c & 0x7FF)


def _mask(c):
    m = ""
    if c & (1 << 24): m += "x"
    if c & (1 << 23): m += "y"
    if c & (1 << 22): m += "z"
    if c & (1 << 21): m += "w"
    return m


def decode_upper(c):
    """Una instruccion upper (32 bits). Devuelve (texto, es_valida)."""
    op, fd, fs, ft = c & 0x3F, (c >> 6) & 0x1F, (c >> 11) & 0x1F, (c >> 16) & 0x1F
    m = _mask(c)
    e, d, t, mac, i = (c >> 31) & 1, (c >> 30) & 1, (c >> 29) & 1, (c >> 28) & 1, (c >> 27) & 1
    item = MICRO_U[op] if op < len(MICRO_U) else None
    name, comp = item if item else (None, None)
    if name is not None and name.startswith("FD_"):
        name = UPPER_FD[name][fd]
        if name is None:
            return ("%08x  %s" % (c, BAD), False)
    if name is None:
        return ("%08x  %s" % (c, BAD), False)
    fdm, fsm, ftm = VF[fd], VF[fs], VF[ft]
    if comp:
        if name.startswith(("ADDA", "SUBA", "MULA", "MADDA", "MSUBA")) and comp in "xyzw":
            ops = "%s, %s, %s" % (ACC, fsm + m, ftm)
        else:
            ops = "%s%s, %s%s, %s" % (fdm, m, fsm, m, ftm)
    elif name in ("ITOF0", "ITOF4", "ITOF12", "ITOF15", "FTOI0", "FTOI4", "FTOI12",
                  "FTOI15", "ABS"):
        ops = "%s, %s" % (fdm + m, fsm + m)
    elif name == "CLIP":
        ops = "%s, %s.w" % (fsm + m, ftm)
    elif name == "NOP":
        ops = ""
    elif name.startswith("ADDA") or name.startswith("SUBA") or name.startswith("MULA") \
            or name.startswith("MADDA") or name.startswith("MSUBA"):
        src = {"i": "%d" % 0, "q": "Q"}.get(name[-1:], None)
        if name.endswith("i"):
            ops = "%s, %s, I" % (ACC, fsm + m)
        elif name.endswith("q"):
            ops = "%s, %s, Q" % (ACC, fsm + m)
        else:
            ops = "%s, %s, %s" % (ACC, fsm + m, ftm)
    elif name.startswith("MADD") or name.startswith("MSUB"):
        if name.endswith("i"):
            ops = "%s%s, %s, %s, I" % (fdm, m, ACC, fsm + m)
        elif name.endswith("q"):
            ops = "%s%s, %s, %s, Q" % (fdm, m, ACC, fsm + m)
        else:
            ops = "%s%s, %s, %s, %s" % (fdm, m, ACC, fsm + m, ftm)
    elif name in ("OPMULA", "OPMSUB"):
        ops = ("%s, %s, %s" % (ACC if name == "OPMULA" else fdm, fsm + m, ftm))
    elif name.endswith("i"):
        ops = "%s%s, %s, I" % (fdm, m, fsm + m)
    elif name.endswith("q"):
        ops = "%s%s, %s, Q" % (fdm, m, fsm + m)
    else:
        ops = "%s%s, %s, %s" % (fdm, m, fsm + m, ftm)
    flags = ""
    if e: flags += "E"
    if d: flags += "D"
    if t: flags += "T"
    if mac: flags += "M"
    if i: flags += "I"
    txt = " %-10s %s" % (name + ("." + m if m and not comp else ""), ops)
    if flags:
        txt += "  [%s]" % flags
    return (txt, True)


def decode_lower(c):
    op = (c >> 25) & 0x7F
    name = MICRO_L[op]
    if name is None:
        return ("%08x  %s" % (c, BAD), False)
    fd, fs, ft = (c >> 6) & 0x1F, (c >> 11) & 0x1F, (c >> 16) & 0x1F
    it, is_, id_ = ft & 15, fs & 15, fd & 15
    m = _mask(c)
    if name == "LOWEROP":
        sub = LOWEROP[c & 0x3F]
        if sub is None:
            return ("%08x  %s" % (c, BAD), False)
        if sub.startswith("T3"):
            nm = T3[sub][fd]
            if nm is None:
                return ("%08x  %s" % (c, BAD), False)
            name = nm
        else:
            name = sub
    if name == "LQ":
        return (" %-10s %s%s, %d(%s)" % ("LQ", VF[ft], m, _imm11(c), VI[is_]), True)
    if name == "SQ":
        return (" %-10s %s%s, %d(%s)" % ("SQ", VF[fs], m, _imm11(c), VI[it]), True)
    if name == "ILW":
        return (" %-10s %s, %d(%s)" % ("ILW", VI[it], _imm11(c), VI[is_]), True)
    if name == "ISW":
        return (" %-10s %s, %d(%s)" % ("ISW", VI[it], _imm11(c), VI[is_]), True)
    if name == "IADDI":
        return (" %-10s %s, %s, %d" % (name, VI[it], VI[is_], _imm5(c)), True)
    if name in ("IADDIU", "ISUBIU"):
        return (" %-10s %s, %s, 0x%x" % (name, VI[it], VI[is_], _imm15(c)), True)
    if name in ("IADD", "ISUB", "IAND", "IOR"):
        return (" %-10s %s, %s, %s" % (name, VI[id_], VI[is_], VI[it]), True)
    if name in ("B", "BAL"):
        return (" %-10s 0x%x" % (name, _imm11(c)), True)
    if name in ("IBEQ", "IBNE"):
        return (" %-10s %s, %s, 0x%x" % (name, VI[it], VI[is_], _imm11(c)), True)
    if name in ("IBLTZ", "IBGTZ", "IBLEZ", "IBGEZ"):
        return (" %-10s %s, 0x%x" % (name.replace("IB", "IB") , VI[is_], _imm11(c)), True)
    if name == "JR":
        return (" %-10s %s" % (name, VI[is_]), True)
    if name == "JALR":
        return (" %-10s %s, %s" % (name, VI[it], VI[is_]), True)
    if name == "MOVE":
        return (" %-10s %s%s, %s%s" % (name, VF[ft], m, VF[fs], m), True)
    if name == "MR32":
        return (" %-10s %s%s, %s%s" % (name, VF[ft], m, VF[fs], m), True)
    if name == "MFIR":
        return (" %-10s %s%s, %s" % (name, VF[ft], m, VI[is_]), True)
    if name == "MTIR":
        return (" %-10s %s, %s.%s" % (name, VI[it], VF[fs], "xyzw"[(c >> 21) & 3]), True)
    if name in ("DIV", "RSQRT"):
        return (" %-10s %s.%s, %s.%s" % (name, VF[fs], "xyzw"[(c >> 21) & 3],
                                        VF[ft], "xyzw"[(c >> 23) & 3]), True)
    if name == "SQRT":
        return (" %-10s %s.%s" % (name, VF[ft], "xyzw"[(c >> 23) & 3]), True)
    if name in ("RINIT", "RXOR"):
        return (" %-10s R, %s.%s" % (name, VF[fs], "xyzw"[(c >> 21) & 3]), True)
    if name in ("RGET", "RNEXT"):
        return (" %-10s %s%s, R" % (name, VF[ft], m), True)
    if name == "MFP":
        return (" %-10s %s%s, P" % (name, VF[ft], m), True)
    if name in ("WAITQ", "WAITP", "LOI"):
        return (" %-10s" % name, True)
    if name in ("XTOP", "XITOP"):
        return (" %-10s %s" % (name, VI[it]), True)
    if name == "XGKICK":
        return (" %-10s %s" % (name, VI[is_]), True)
    if name in ("FCAND", "FCEQ", "FCOR"):
        return (" %-10s 0x%06x" % (name, c & 0xFFFFFF), True)
    if name in ("FCSET", "FSSET"):
        return (" %-10s 0x%06x" % (name, c & 0xFFFFFF), True)
    if name in ("FSEQ", "FSAND", "FSOR"):
        return (" %-10s %s, 0x%03x" % (name, VI[it], c & 0xFFF), True)
    if name in ("FMAND", "FMEQ", "FMOR"):
        return (" %-10s %s, %s" % (name, VI[it], VI[is_]), True)
    if name == "FCGET":
        return (" %-10s %s" % (name, VI[it]), True)
    if name in ("ESADD", "ERSADD", "ELENG", "ERLENG", "EATANxy", "EATANxz", "ESUM"):
        return (" %-10s %s%s" % (name, VF[fs], m), True)
    if name in ("ERCPR", "ESQRT", "ERSQRT", "ESIN", "EATAN", "EEXP"):
        return (" %-10s %s.%s" % (name, VF[fs], "xyzw"[(c >> 21) & 3]), True)
    return (" %-10s %08x" % (name, c), True)


def disasm(data, off, n, pc0=0, lower_first=False):
    out = []
    for i in range(n):
        p = off + i * 8
        if p + 8 > len(data):
            break
        a, b = struct.unpack_from("<II", data, p)
        low, up = (a, b) if not lower_first else (b, a)
        up_t, up_ok = decode_upper(up)
        lo_t, lo_ok = decode_lower(low)
        out.append((pc0 + i * 2, up_t, lo_t, up_ok or lo_ok))
    return out


def scan(data, win=0x4000):
    """Puntua cada ventana de 16 KiB por fraccion de instrucciones validas."""
    best = []
    step = 0x400
    for off in range(0, max(1, len(data) - win), step):
        seg = data[off:off + win]
        if len(seg) < win:
            break
        ok = tot = 0
        for i in range(0, win, 8):
            a, b = struct.unpack_from("<II", seg, i)
            _, uo = decode_upper(b)
            _, lo = decode_lower(a)
            ok += uo + lo
            tot += 2
        best.append((ok / tot, off))
    best.sort(reverse=True)
    return best[:10]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("file", nargs="?")
    ap.add_argument("--off", default="0")
    ap.add_argument("--len", default=64, type=lambda s: int(s, 0), help="instrucciones (64 bits)")
    ap.add_argument("--pc", default=0, type=lambda s: int(s, 0))
    ap.add_argument("--lower-first", action="store_true", help="la palabra lower va primero")
    ap.add_argument("--scan", action="store_true", help="puntuar ventanas de 16 KiB")
    ap.add_argument("--dump", metavar="FICHERO", help="copiar a FICHERO el bloque (--off/--len)")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args()

    if a.selftest:
        # NOP upper y LQ lower conocidos
        print(decode_upper(0x000002FF))
        print(decode_lower(0x00000000))
        print(decode_lower((0x30 << 25) | (1 << 16) | (2 << 11) | 3))   # IADD vi1, vi2, vi3
        return 0

    if not a.file:
        ap.error("falta el fichero")
    data = open(a.file, "rb").read()
    if a.scan:
        for score, off in scan(data):
            print("0x%06X  validas %.2f%%" % (off, score * 100))
        return 0

    off = int(a.off, 0)
    if a.dump:
        open(a.dump, "wb").write(data[off:off + a.len * 8])
        print("%s: %d bytes desde 0x%X" % (a.dump, min(a.len * 8, len(data) - off), off))
        return 0
    for pc, up_t, lo_t, ok in disasm(data, off, a.len, a.pc, a.lower_first):
        print("%04x  %-46s | %s" % (pc, up_t.strip(), lo_t.strip()))
    return 0


if __name__ == "__main__":
    sys.exit(main())
