#!/usr/bin/env python3
"""Genera runtime/common/pes2021_morphs.h desde gestos_pes6.json y BONE_REGION.

La tabla de gestos faciales PES 6 (15 gestos x 3 componentes por hueso de control) se
hornea en el conversor nativo de caras PES 2019/2020/2021 del menu (pes2021face.c); este
script mantiene el array C en sincronia con tools/cara/gestos_pes6.json y el mapeo
hueso->region de morph_rig.py.

Uso:
  python3 tools/cara/morph_tabla_c.py [SALIDA.h] [--json TABLA.json] [--check]

Por defecto escribe runtime/common/pes2021_morphs.h. --check falla si el archivo difiere.
"""
import argparse
import json
import os
import sys

AQUI = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(AQUI, "..", ".."))
sys.path.insert(0, AQUI)
import morph_rig as MR  # noqa: E402


def fmt(v):
    s = "%.9g" % float(v)
    if "." not in s and "e" not in s and "E" not in s:
        s += ".0"
    return s + "f"


def genera(tabla, bone_region):
    lines = [
        "/* PES6PORT — tabla de gestos PES 6 por hueso facial (generada de "
        "tools/cara/gestos_pes6.json + morph_rig.BONE_REGION). */",
        "#ifndef PES6_PES2021_MORPHS_H",
        "#define PES6_PES2021_MORPHS_H",
        "typedef struct { const char *bone; float t[15][3]; } p21_morph_entry;",
        "static const p21_morph_entry P21_MORPHS[] = {",
    ]
    for bone, region in sorted(bone_region.items()):
        if region not in tabla:
            continue
        vals = tabla[region]
        if len(vals) != 15:
            raise SystemExit("region %s: %d gestos (se esperan 15)" % (region, len(vals)))
        tri = ", ".join("{%s,%s,%s}" % (fmt(v[0]), fmt(v[1]), fmt(v[2])) for v in vals)
        lines.append('  { "%s", { %s } },' % (bone, tri))
    lines.append("};")
    lines.append("#define P21_MORPHS_COUNT ((int)(sizeof(P21_MORPHS)/sizeof(P21_MORPHS[0])))")
    lines.append("#endif")
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("salida", nargs="?", default=os.path.join(ROOT, "runtime", "common", "pes2021_morphs.h"),
                    help="cabecera C de salida (por defecto runtime/common/pes2021_morphs.h)")
    ap.add_argument("--json", default=MR.TABLA_DEF, help="tabla JSON de gestos (gestos_pes6.json)")
    ap.add_argument("--check", action="store_true", help="no escribe; falla si el archivo difiere")
    a = ap.parse_args()
    tabla = json.load(open(a.json, encoding="utf-8"))
    out = genera(tabla, MR.BONE_REGION)
    if a.check:
        cur = open(a.salida, encoding="utf-8").read() if os.path.isfile(a.salida) else ""
        if cur != out:
            raise SystemExit("difiere: %s (regeneralo con tools/cara/morph_tabla_c.py)" % a.salida)
        print("%s: al dia (%d huesos, 15 gestos)" % (a.salida, out.count('{ "')))
        return 0
    with open(a.salida, "w", encoding="utf-8") as f:
        f.write(out)
    print("%s: %d huesos, 15 gestos (%d B)" % (a.salida, out.count('{ "'), len(out)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
