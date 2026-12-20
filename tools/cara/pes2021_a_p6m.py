#!/usr/bin/env python3
"""Importador de modelos PES 2021 (cara + cuello + ojos + pelo) -> P6M.

Para convertir una cara estandar (PES 2019/2020/2021) a un unico assets/heads/<id>.p6m,
pidiendo/guardando dt00_x64.cpk, face_diff.bin y color de iris, usar pes2021_a_cara.py.

Uso normal, con la carpeta de un mod PES 2021 descomprimido (contiene face_high.fmdl,
hair_high.fmdl y los .ftex de sourceimages, p.ej. el zip de Valderrama):

  pes2021_a_p6m.py CARPETA_DEL_MOD SALIDA.p6m [--cuerpo CUERPO.p6m] [--down 8|12|16]

Busca recursivamente face_high.fmdl, hair_high.fmdl, face_bsm_alp.ftex y
hair_parts_bsm_alp.ftex (si hay copias 2019 y 2021 elige las de /2021/; si sigue habiendo
varias, error o --face/--hair/--piel-ftex/--pelo-ftex). Decodifica los FTEX con
`ftex_png.py` (DXT5 y BC7) y llama a `fmdl_cabeza.py` con la configuracion por defecto:

  - todo PES 2021 tal cual: pieza 2 + pieza 0 (ovalo de la cuenca del ojo que cierra el
    hueco con la textura de piel; cuello/pecho recortado) + las 4 mallas de pelo; sin ojos
    sinteticos ni deformar la cara; piel a 1024, pelo a 1024;
  - corte al cuello por defecto replicando el borde inferior de la cara de Nico Paz (bucle
    de 10 vertices = aro del cuello del cuerpo), sin tapa ni estirados, con el borde de la
    piel alineado al aro del cuerpo PS2; `--sin-corte` deja la pieza 0 completa (modo
    unificado antiguo);
  - ajuste canonico 1/16 + escala Y PSP sobre el hueso t1_16, con bajada --down 16 por
    defecto (--down 8/12 disponibles; recorta el cuello visible) y escala horizontal 0.94
    (ox=1.0, oz=5.0: cara atras para que la pieza frontal del cuello no sobresalga y el
    borde se alinee de forma uniforme con el aro del cuerpo);
  - detalles finos del ojo: piezas 1/3 eyeline y 5 pestañas (face_eyelash_alp.ftex de
    dt00, DXT5 512x256, via --pestanas-ftex/--pestanas-png; sin atlas procedural ni
    desplazamiento de pestañas); la pieza 6 (oclusion) no se incluye por defecto porque
    oscurecia el ojo entero (solo con --oclusion-png/--oclusion-ftex);
    piel a 1024 y pelo a 1024; las mallas del pelo se clasifican por material (el cuero
    cabelludo auxiliar de hair_high se omite, el pelo rizado con alpha-test 64 se conserva
    y las mallas 2/3 del anillo/choker amarillo-rosa se eliminan);
  - material del pelo con alpha-test GEQUAL 64 (--pelo-atest N para cambiarlo);
  - --piel-tono 0..3 (0 blanca, 1 triguena, 2 morena, 3 negra) recolorea solo la piel de
    la textura al tono PES 6 elegido (tono_piel.py), sin tocar labios, pelo, ojos,
    cejas, barba ni detalles finos;
  - oral.fmdl (dientes/boca interior) con oral_bsm.ftex (DXT1) si existen (--oral-ftex/--oral-png,
    --sin-oral para quitarlo); se exporta a parte con p6m_a_runtime.py --boca;
  - ojos comunes eye_new.fmdl/eye.fmdl con eye_sclera_bsm.ftex colocados con face_diff.bin
    (eyes_size + eyeL/eyeR; --ojos-fmdl/--ojos-ftex/--ojos-png/--face-diff, --sin-ojos) y
    color de iris eye_color_sub_XX.ftex de dt00 (--ojos-color-ftex/--ojos-color-png); se
    exportan con p6m_a_runtime.py --ojos.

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
    if fmt == 2:
        im, info = FTEX.decodifica_dxt1(d, w, h, 0)
    elif fmt == 4:
        im, info = FTEX.decodifica_dxt5(d, 0, w, h)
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
    ap.add_argument("--piel-tono", type=int, choices=(0, 1, 2, 3),
                    help="tono de piel PES 6 (0 blanca, 1 triguena, 2 morena, 3 negra) "
                         "aplicado solo a la piel; conserva labios, pelo, ojos, cejas, barba y "
                         "detalles finos (por defecto no se toca)")
    ap.add_argument("--pelo-png", help="PNG de pelo ya decodificado")
    ap.add_argument("--oclusion-ftex", help="eye_occlusion_alp.ftex explicito (opcional; por defecto sin oclusion)")
    ap.add_argument("--oclusion-png", help="PNG de oclusion del ojo ya decodificado (opcional; por defecto sin oclusion)")
    ap.add_argument("--ojos-fmdl", help="eye_new.fmdl / eye.fmdl comun (globos oculares)")
    ap.add_argument("--face-diff", help="face_diff.bin explicito (por defecto se busca en el mod)")
    ap.add_argument("--ojos-ftex", help="eye_sclera_bsm.ftex explicito")
    ap.add_argument("--ojos-png", help="PNG de ojos ya decodificado")
    ap.add_argument("--ojos-color-ftex", help="eye_color_sub_XX.ftex de dt00 (color de iris)")
    ap.add_argument("--ojos-color-png", help="PNG de eye_color_sub_XX ya decodificado")
    ap.add_argument("--sin-ojos", action="store_true", help="no incluir globos oculares")
    ap.add_argument("--oral-fmdl", help="oral.fmdl explicito (dientes/boca interior)")
    ap.add_argument("--oral-ftex", help="oral_bsm.ftex explicito")
    ap.add_argument("--oral-png", help="PNG de dientes ya decodificado")
    ap.add_argument("--sin-oral", action="store_true", help="no incluir oral.fmdl")
    ap.add_argument("--bajar-dientes-superiores", type=float,
                    help="desplaza hacia abajo los dientes superiores del oral.fmdl, en "
                         "unidades de cara del juego/P6M; si se omite usa el preset oficial (30 u en Ronaldinho)")
    ap.add_argument("--bajar-dientes-inferiores", type=float,
                    help="desplaza hacia abajo los dientes inferiores del oral.fmdl, en "
                         "unidades de cara del juego/P6M; si se omite usa el preset oficial (10 u en Ronaldinho)")
    # opciones que se pasan a fmdl_cabeza.py
    ap.add_argument("--cuerpo", help="P6M FULL del cuerpo donde fusionar la cabeza")
    ap.add_argument("--down", type=float, help="bajada menton-cuello (por defecto 16; p.ej. 8 o 12)")
    ap.add_argument("--escala-xz", type=float, help="escala horizontal del cuello/pecho (auto; 0.94 canonica)")
    ap.add_argument("--sin-auto-ajuste", action="store_true",
                    help="no ajustar automaticamente down/escala/offset al aro del cuello")
    ap.add_argument("--sin-solapa-cuello", action="store_true",
                    help="no anadir el labio interno oculto del cuello")
    ap.add_argument("--pitch", type=float, help="giro de cabeceo en grados (8.0 por defecto; 0 sin giro)")
    ap.add_argument("--pelo-atest", type=int, help="alpha-test GEQUAL del pelo (por defecto 64)")
    ap.add_argument("--pestanas-ftex", help="face_eyelash_alp.ftex de dt00 (DXT5 512x256)")
    ap.add_argument("--pestanas-png", help="PNG de pestañas ya decodificado (face_eyelash_alp)")
    ap.add_argument("--pestanas-atest", type=int, help="alpha-test GEQUAL de pestañas (32)")
    ap.add_argument("--pestanas-dx", type=float, help="desplazamiento extra de pestañas (0)")
    ap.add_argument("--oclusion-alfa", type=float, help="factor alfa de la oclusion (1.0)")
    ap.add_argument("--sin-detalles", action="store_true", help="sin eyeline/pestañas/oclusion")
    ap.add_argument("--sin-pestanas", action="store_true")
    ap.add_argument("--sin-eyeline", action="store_true")
    ap.add_argument("--sin-oclusion", action="store_true")
    ap.add_argument("--corte-y", type=float, help="corte horizontal y>=Y en vez de la curva de Nico")
    ap.add_argument("--sin-corte", action="store_true",
                    help="no recortar: pieza 0 completa (cuello/pecho PES 2021, modo unificado antiguo)")
    ap.add_argument("--sin-ajuste-cuello", action="store_true",
                    help="no alinear el borde del corte con el aro del cuello del cuerpo")
    ap.add_argument("--ajuste-cuello", action="store_true",
                    help="compatibilidad: la alineacion uniforme al aro ya es el modo por defecto")
    ap.add_argument("--corte-nico", action="store_true",
                    help="compatibilidad: el corte por curva de Nico ya es el modo por defecto")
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
    oral = None if a.sin_oral else (a.oral_fmdl or busca(a.mod, "oral.fmdl"))
    ojos = None if a.sin_ojos else (a.ojos_fmdl or busca(a.mod, "eye_new.fmdl"))
    fdiff = None if a.sin_ojos else (a.face_diff or busca(a.mod, "face_diff.bin"))
    print("face: %s" % face)
    if hair:
        print("hair: %s" % hair)
    if oral:
        print("oral: %s" % oral)
    if ojos:
        print("ojos: %s" % ojos)
    if ojos and fdiff:
        print("face_diff: %s" % fdiff)

    with tempfile.TemporaryDirectory(prefix="pes2021_p6m_") as tmp:
        piel_png = a.piel_png
        cara_pes2020 = False
        if not piel_png:
            ftex = a.piel_ftex or busca(a.mod, "face_bsm_alp.ftex")
            if not ftex:
                raise SystemExit("no encuentro face_bsm_alp.ftex o --piel-png")
            # Diferencia exclusiva de caras oficiales de PES 2020: su FTEX de piel es BC7
            # troceado en flujos zlib (frente al unico de PES 2021/DXT5 de los mods).
            # Solo en ese caso fmdl_cabeza omite fox_head_shell_mat/fox_hair_decal_mat.
            try:
                cara_pes2020 = FTEX.es_bc7_troceado(open(ftex, "rb").read())
            except Exception:
                cara_pes2020 = False
            if cara_pes2020:
                print("cara oficial PES 2020 detectada (FTEX BC7 troceado): pelo sin head_shell/decal")
            piel_png = os.path.join(tmp, "piel.png")
            decodifica(ftex, piel_png)
        pelo_png = a.pelo_png
        if not pelo_png and hair and not a.sin_pelo:
            ftex = a.pelo_ftex or busca(a.mod, "hair_parts_bsm_alp.ftex")
            if not ftex:
                raise SystemExit("no encuentro hair_parts_bsm_alp.ftex o --pelo-png")
            pelo_png = os.path.join(tmp, "pelo.png")
            decodifica(ftex, pelo_png)
        # La oclusion del ojo (pieza 6, alfa oscura sobre el globo) oscurecia el ojo entero en
        # partido: no se incluye por defecto. Solo si se pide --oclusion-png/--oclusion-ftex.
        ocl_png = a.oclusion_png
        if not a.sin_detalles and not a.sin_oclusion and not ocl_png and a.oclusion_ftex:
            ftex = a.oclusion_ftex
            ocl_png = os.path.join(tmp, "oclusion.png")
            decodifica(ftex, ocl_png)

        pest_png = a.pestanas_png
        if not a.sin_detalles and not a.sin_pestanas and not pest_png:
            ftex = a.pestanas_ftex
            if not ftex:
                try:
                    ftex = busca(a.mod, "face_eyelash_alp.ftex")
                except SystemExit:
                    ftex = None
            if ftex:
                pest_png = os.path.join(tmp, "pestanas.png")
                decodifica(ftex, pest_png)

        oral_png = a.oral_png
        if oral and not a.sin_detalles and not oral_png:
            ftex = a.oral_ftex or busca(a.mod, "oral_bsm.ftex")
            if ftex:
                oral_png = os.path.join(tmp, "oral.png")
                decodifica(ftex, oral_png)
            else:
                print("aviso: oral.fmdl sin oral_bsm.ftex; no se anaden dientes (usa --oral-ftex/--oral-png)",
                      file=sys.stderr)
        ojos_color_png = a.ojos_color_png
        if ojos and not ojos_color_png and a.ojos_color_ftex:
            ojos_color_png = os.path.join(tmp, "ojos_color.png")
            decodifica(a.ojos_color_ftex, ojos_color_png)
        ojos_png = a.ojos_png
        if ojos and not ojos_png:
            ftex = a.ojos_ftex or busca(a.mod, "eye_sclera_bsm.ftex")
            if ftex:
                ojos_png = os.path.join(tmp, "ojos.png")
                decodifica(ftex, ojos_png)
            else:
                print("aviso: sin eye_sclera_bsm.ftex para los ojos (usa --ojos-ftex/--ojos-png)",
                      file=sys.stderr)
        argv = ["fmdl_cabeza.py", face, hair or "-", a.salida, "--piel", piel_png]
        if a.piel_tono is not None:
            argv += ["--piel-tono", str(a.piel_tono)]
        if oral and oral_png:
            argv += ["--oral", oral, "--oral-png", oral_png]
        if ojos and ojos_png:
            argv += ["--ojos-fmdl", ojos, "--ojos-png", ojos_png]
            if fdiff:
                argv += ["--face-diff", fdiff]
            if ojos_color_png:
                argv += ["--ojos-color", ojos_color_png]
        if pelo_png:
            argv += ["--pelo-png", pelo_png]
        if ocl_png:
            argv += ["--oclusion", ocl_png]
        if pest_png:
            argv += ["--pestanas-png", pest_png]
        for opt, val in (("--cuerpo", a.cuerpo), ("--down", a.down),
                         ("--escala-xz", a.escala_xz), ("--pitch", a.pitch),
                         ("--pelo-atest", a.pelo_atest), ("--corte-y", a.corte_y),
                         ("--pestanas-atest", a.pestanas_atest),
                         ("--pestanas-dx", a.pestanas_dx),
                         ("--oclusion-alfa", a.oclusion_alfa),
                         ("--bajar-dientes-superiores", a.bajar_dientes_superiores),
                         ("--bajar-dientes-inferiores", a.bajar_dientes_inferiores),
                         ("--offset", a.offset), ("--hueso", a.hueso)):
            if val is not None:
                argv += [opt, str(val)]
        if cara_pes2020:
            argv.append("--pes2020")
        for flag in ("--sin-corte", "--corte-nico", "--sin-ajuste-cuello", "--ajuste-cuello",
                     "--sin-auto-ajuste", "--sin-solapa-cuello", "--corte-pelo", "--sin-pelo", "--sin-cuello",
                     "--sin-detalles", "--sin-pestanas", "--sin-eyeline", "--sin-oclusion"):
            if getattr(a, flag[2:].replace("-", "_")):
                argv.append(flag)
        sys.argv = argv
        CAB.main()


if __name__ == "__main__":
    main()
