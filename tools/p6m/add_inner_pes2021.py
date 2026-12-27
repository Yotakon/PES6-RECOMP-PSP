#!/usr/bin/env python3
"""Agrega a los cuerpos P6M el inner real de PES 2021 (manga con arrugas, nodo 0x65 cat 54).

Uso:
  add_inner_pes2021.py DIRECTORIO INNER.p6m [--help]

INNER.p6m es el inner.fmdl de PES 2021 (pieza accessory, sin skin_dirt) convertido a P6M
con el retarget A->T de `tools/ps2/bodies_p6m_pes2021.py --retarget-huesos`, de modo que
cae en la pose T de los cuerpos PES 6 PS2. El script exige que el cuerpo no tenga ya
piezas 54/55/56, comprueba que los 19 huesos t1 y sus inv_bind coinciden con el cuerpo,
anade sus vertices/indices como seccion node 0x65 cat 54 (el runtime la sustituye por la
piel 3/31/34/35 solo con inner y la pinta con la textura de arrugas)."""
import argparse
import glob
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p6m_lib as P  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("directorio", help="carpeta con body*.p6m (cuerpos P6M sin inner)")
    ap.add_argument("inner", help="P6M del inner.fmdl PES 2021 en T-pose (accessory)")
    a = ap.parse_args()
    inn = P.read_p6m_file(a.inner)
    if len(inn["bones"]) != 19:
        sys.exit("%s: se esperaban 19 huesos t1, hay %d" % (a.inner, len(inn["bones"])))
    if not inn["vertices"] or not inn["indices"]:
        sys.exit("%s: inner vacio" % a.inner)
    ib = inn["vertices"]
    for v in ib:
        j = v[4]
        if any(jj >= 19 for jj in j):
            sys.exit("%s: joint fuera de t1_00..t1_18: %r" % (a.inner, j))
    files = sorted(glob.glob(os.path.join(a.directorio, "body*.p6m")))
    if not files:
        sys.exit("%s: sin body*.p6m" % a.directorio)
    done = skipped = 0
    for path in files:
        m = P.read_p6m_file(path)
        secs = m["sections"]
        if any(s["node"] == 0x65 and s["cat"] in (54, 55, 56) for s in secs):
            skipped += 1
            continue
        if not any(s["node"] == 0x65 and s["cat"] in (3, 31, 34, 35) for s in secs):
            skipped += 1
            continue
        if len(m["bones"]) < 19:
            sys.exit("%s: cuerpo sin 19 huesos t1" % path)
        for i in range(19):
            bb, bi = m["bones"][i], inn["bones"][i]
            if bb["name"] != bi["name"] or bb["parent"] != bi["parent"]:
                sys.exit("%s: hueso %d no coincide con el inner (%s/%s)" %
                         (path, i, bb["name"], bi["name"]))
            if any(abs(x - y) > 1e-3 for x, y in zip(bb["inv_bind"], bi["inv_bind"])):
                sys.exit("%s: inv_bind de %s no coincide con el inner" % (path, bb["name"]))
        V = list(m["vertices"])
        I = list(m["indices"])
        base = len(V)
        off = len(I)
        V.extend(ib)
        I.extend(i + base for i in inn["indices"])
        ins = dict(inn["sections"][0], node=0x65, cat=54, mat=0,
                   first_index=off, index_count=len(inn["indices"]))
        secs.append(ins)
        m["vertices"], m["indices"], m["sections"] = V, I, secs
        P.write_p6m(path, m)
        done += 1
    print("inner PES2021: %d cuerpos con inner, %d sin cambios" % (done, skipped))


if __name__ == "__main__":
    main()
