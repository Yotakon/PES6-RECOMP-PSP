#!/usr/bin/env python3
"""Lectura de face_diff.bin (PES 2018-2021) y colocacion de los ojos comunes.

Formato FACE v5 (960 B), tal como lo usa PES_Face_Hair_Modifier (MjTs140914/lucky):
  - 0x08: 3 float, eyes_size (escala de los globos oculares)
  - 0x3c: 3 float, posicion de la boca por defecto (solo si no hay oral.fmdl; oral.fmdl
    manda y sobrescribe la boca)
  - 0x150: 3 float, eyes_posR (desplazamiento del ojo derecho)
  - 0x160: 3 float, eyes_posL (desplazamiento del ojo izquierdo)
Los origenes por defecto de los ojos en coordenadas crudas del FMDL (x lateral, y arriba,
z delante) son los de los objetos eyeL/eyeR del addon y coinciden con los centros de
eye_new.fmdl:
  L = (+0.02807705, 1.69668636147, 0.1448301-0.00362)
  R = (-0.02754705, 1.69682636147, 0.1446231-0.00362)
Transformacion (misma que el addon, pasada a ejes crudos del FMDL):
  raw = origen + (P - origen) * eyes_size + (-pos[2], +pos[0], -pos[1])
Si la posicion resultante queda enterrada (y < 0: plantilla "hidden EEEEE", p. ej.
pos[0] = -19.9957), face_diff oculta los globos y no se anaden (no se inventa posicion).
Probado con el face_diff del mod Valderrama (ojos visibles, eyes_size 1.08) y con una
plantilla oculta (eyes_size 1.3, eyeL/R x=-19.995, boca -20.001).

  face_diff.py info face_diff.bin
"""
import argparse
import struct
import sys

EYE_ORIGINS = {
    "L": (0.02807705, 1.69668636147, 0.1448301 - 0.00362),
    "R": (-0.02754705, 1.69682636147, 0.1446231 - 0.00362),
}


def lee(path):
    d = open(path, "rb").read()
    if len(d) < 0x16c or d[:4] != b"FACE":
        raise SystemExit("no es face_diff.bin FACE: %s" % path)
    ver = struct.unpack_from("<I", d, 4)[0]
    if ver != 5:
        raise SystemExit("face_diff version %d no soportada (se espera 5)" % ver)
    return dict(
        version=ver,
        eyes_size=struct.unpack_from("<3f", d, 0x08),
        mouth=struct.unpack_from("<3f", d, 0x3c),
        eyeR=struct.unpack_from("<3f", d, 0x150),
        eyeL=struct.unpack_from("<3f", d, 0x160),
    )


def aplica_ojos(P, bone_names, weights, fd):
    """Transforma los vertices crudos del FMDL de ojos (eye_new/eye) segun face_diff.

    P: (N,3) posiciones crudas FMDL (x lateral, y arriba, z delante).
    bone_names/weights: esqueleto y matriz (N, nbones) del FMDL de ojos; cada vertice se
    asigna a skf_eye_l o skf_eye_r por sus pesos (sin suponer por coordenada).
    Devuelve (P_mod, visible, info); visible=False si face_diff entierra los ojos.
    """
    import numpy as np
    P = np.asarray(P, float)
    bn = list(bone_names)
    if "skf_eye_l" not in bn or "skf_eye_r" not in bn:
        raise SystemExit("el FMDL de ojos no tiene huesos skf_eye_l/skf_eye_r")
    il, ir = bn.index("skf_eye_l"), bn.index("skf_eye_r")
    wl, wr = weights[:, il], weights[:, ir]
    maskL = wl > wr
    maskR = wr >= wl
    if not maskL.any() or not maskR.any():
        raise SystemExit("no puedo separar los ojos por pesos skf_eye_l/skf_eye_r")
    s = float(fd["eyes_size"][0])
    if max(abs(x - s) for x in fd["eyes_size"]) > 1e-4:
        raise SystemExit("eyes_size no uniforme: %r" % (fd["eyes_size"],))
    info = {}
    out = P.copy()
    targets = {}
    for side, mask, pos in (("L", maskL, fd["eyeL"]), ("R", maskR, fd["eyeR"])):
        delta = np.array((-pos[2], pos[0], -pos[1]), float)
        C = np.array(EYE_ORIGINS[side], float)
        targets[side] = C + delta
        out[mask] = C + (P[mask] - C) * s + delta
        info[side] = dict(center=targets[side], delta=delta)
    visible = not (targets["L"][1] < 0.0 and targets["R"][1] < 0.0)
    info.update(scale=s, visible=visible)
    return out, visible, info


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("info", help="muestra ojos/boca de un face_diff.bin")
    p.add_argument("archivo")
    a = ap.parse_args()
    fd = lee(a.archivo)
    print("%s: FACE v%d eyes_size=%.4f" % (a.archivo, fd["version"], fd["eyes_size"][0]))
    print("  boca (rel): %s" % (tuple(round(x, 4) for x in fd["mouth"]),))
    for side, key in (("L", "eyeL"), ("R", "eyeR")):
        pos = fd[key]
        d = (-pos[2], pos[0], -pos[1])
        C = EYE_ORIGINS[side]
        c = (C[0] + d[0], C[1] + d[1], C[2] + d[2])
        print("  ojo %s: pos=%s delta=%s centro_crudo=(%.4f, %.4f, %.4f)%s" % (
            side, tuple(round(x, 4) for x in pos), tuple(round(x, 4) for x in d),
            c[0], c[1], c[2], "  [OCULTO]" if c[1] < 0 else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
