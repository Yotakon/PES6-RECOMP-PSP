#!/usr/bin/env python3
"""Importador por defecto de modelos PES 2021 (cara + cuello + ojos + pelo) -> P6M.

Uso normal, con la carpeta de un mod PES 2021 descomprimido (contiene face_high.fmdl,
hair_high.fmdl y los .ftex de sourceimages, p.ej. el zip de Valderrama):

  pes2021_a_p6m.py CARPETA_DEL_MOD SALIDA.p6m [--cuerpo CUERPO.p6m] [--down 8|12]

Busca recursivamente face_high.fmdl, hair_high.fmdl, face_bsm_alp.ftex y
hair_parts_bsm_alp.ftex (si hay copias 2019 y 2021 elige las de /2021/; si sigue habiendo
varias, error o --face/--hair/--piel-ftex/--pelo-ftex). Decodifica los FTEX con
`ftex_png.py` (DXT5 y BC7) y llama a `fmdl_cabeza.py` con la configuracion por defecto:

  - todo PES 2021 tal cual: pieza 2 + pieza 0 completa (cuello/pecho + ovalo de la cuenca
    del ojo que cierra el hueco con la textura de piel) + las 4 mallas de pelo; sin ojos
    sinteticos ni deformar la cara; piel a 512, pelo a 1024;
  - corte al cuello replicando el borde inferior de la cara de Nico Paz (bucle de 10
    vertices = aro del cuello del cuerpo), sin tapa ni estirados;
  - ajuste canonico 1/16 + escala Y PSP sobre el hueso t1_16, ox=0.7, oz=1.0 y
    --down 8 por defecto (--down 12 tambien disponible);
  - material del pelo con alpha-test GEQUAL 64 (--pelo-atest N para cambiarlo).

Las opciones de abajo se pasan tal cual a fmdl_cabeza.py. Si solo se quiere un trozo
(p.ej. cabeza sin pelo o sin recortar), para eso siguen estando fmdl_face.py /
fmdl_pelo.py / fmdl_cabeza.py por separado.

  ftex_png.py F.ftex S.png   # decodificar un FTEX suelto (DXT5 o BC7)
"""
import argparse
import os
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ftex_png as FTEX  # noqa: E402
import fmdl_cabeza as CAB  # noqa: E402


def busca(root, nombre, preferir="2021"):
    hits = []
    for dp, _, files in os.walk(root):
        if nombre in files:
            hits.append(os.path.join(dp, nombre))
    if not hits:
        return None
    if len(hits) > 1 and preferir:
        pref = [h for h in hits if os.sep + preferir + os.sep in h.replace("\\", "/")]
        if len(pref) == 1:
            return pref[0]
        if pref:
            hits = pref
    if len(hits) > 1:
        raise SystemExit("varios %s en %s:\n  %s\nusa --%s para elegir uno" % (
            nombre, root, "\n  ".join(hits), nombre.split(".")[0].replace("_high", "")))
    return hits[0]


def decodifica(ftex, png):
    d = open(ftex, "rb").read()
    w, h, fmt = FTEX.cabecera(d)
    if fmt == 4:
        im, info = FTEX.decodifica_dxt5(d, 0)
    elif fmt == 11:
        im, info = FTEX.decodifica_bc7(d, w, h, 0)
    else:
        raise SystemExit("formato FTEX %d no soportado en %s" % (fmt, ftex))
    im.save(png)
    print("  FTEX %s -> %s  %s" % (os.path.basename(ftex), os.path.basename(png), info))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mod", help="carpeta del mod PES 2021 descomprimido (se busca dentro)")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--face", help="face_high.fmdl explicito (si no se busca en mod)")
    ap.add_argument("--hair", help="hair_high.fmdl explicito")
    ap.add_argument("--piel-ftex", help="face_bsm_alp.ftex explicito")
    ap.add_argument("--pelo-ftex", help="hair_parts_bsm_alp.ftex explicito")
    ap.add_argument("--piel-png", help="PNG de piel ya decodificado (evita buscar el ftex)")
    ap.add_argument("--pelo-png", help="PNG de pelo ya decodificado")
    # opciones que se pasan a fmdl_cabeza.py
    ap.add_argument("--cuerpo", help="P6M FULL del cuerpo donde fusionar la cabeza")
    ap.add_argument("--down", type=float, help="bajada menton-cuello (por defecto 8; p.ej. 12)")
    ap.add_argument("--pelo-atest", type=int, help="alpha-test GEQUAL del pelo (por defecto 64)")
    ap.add_argument("--corte-y", type=float, help="corte horizontal y>=Y en vez de la curva de Nico")
    ap.add_argument("--sin-corte", action="store_true", help="cabeza completa sin recortar")
    ap.add_argument("--corte-pelo", action="store_true", help="recortar tambien el pelo")
    ap.add_argument("--sin-pelo", action="store_true", help="no incluir el pelo")
    ap.add_argument("--sin-cuello", action="store_true", help="no incluir la pieza 0")
    ap.add_argument("--offset", help="x,y,z de la cara en espacio del cuerpo")
    ap.add_argument("--hueso", help="hueso de la cabeza en el SKEL del cuerpo (t1_16)")
    a = ap.parse_args()

    if not os.path.isdir(a.mod):
        raise SystemExit("no es una carpeta: %s" % a.mod)
    face = a.face or busca(a.mod, "face_high.fmdl")
    if not face:
        raise SystemExit("no encuentro face_high.fmdl dentro de %s" % a.mod)
    hair = a.hair or busca(a.mod, "hair_high.fmdl")
    if not hair and not a.sin_pelo:
        print("aviso: no hay hair_high.fmdl; se importa sin pelo", file=sys.stderr)
    print("face: %s" % face)
    if hair:
        print("hair: %s" % hair)

    with tempfile.TemporaryDirectory(prefix="pes2021_p6m_") as tmp:
        piel_png = a.piel_png
        if not piel_png:
            ftex = a.piel_ftex or busca(a.mod, "face_bsm_alp.ftex")
            if not ftex:
                raise SystemExit("no encuentro face_bsm_alp.ftex o --piel-png")
            piel_png = os.path.join(tmp, "piel.png")
            decodifica(ftex, piel_png)
        pelo_png = a.pelo_png
        if not pelo_png and hair and not a.sin_pelo:
            ftex = a.pelo_ftex or busca(a.mod, "hair_parts_bsm_alp.ftex")
            if not ftex:
                raise SystemExit("no encuentro hair_parts_bsm_alp.ftex o --pelo-png")
            pelo_png = os.path.join(tmp, "pelo.png")
            decodifica(ftex, pelo_png)

        argv = ["fmdl_cabeza.py", face, hair or "-", a.salida, "--piel", piel_png]
        if pelo_png:
            argv += ["--pelo-png", pelo_png]
        for opt, val in (("--cuerpo", a.cuerpo), ("--down", a.down),
                         ("--pelo-atest", a.pelo_atest), ("--corte-y", a.corte_y),
                         ("--offset", a.offset), ("--hueso", a.hueso)):
            if val is not None:
                argv += [opt, str(val)]
        for flag in ("--sin-corte", "--corte-pelo", "--sin-pelo", "--sin-cuello"):
            if getattr(a, flag[2:].replace("-", "_")):
                argv.append(flag)
        sys.argv = argv
        CAB.main()


if __name__ == "__main__":
    main()
