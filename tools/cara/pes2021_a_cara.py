#!/usr/bin/env python3
"""Conversor estandar de caras PES 2019/2020/2021 -> un unico P6M de cabeza (assets/heads).

Uso normal:
  pes2021_a_cara.py MOD --id 1475 --salida assets/heads/1475.p6m

Hace el flujo completo con los datos reales del mod y de dt00_x64.cpk:
  1. Busca face_high.fmdl, hair_high.fmdl, oral.fmdl, face_diff.bin, eye_sclera_bsm.ftex
     y las texturas del mod. Solo acepta caras PES 2019/2020/2021 (FMDL/FTEX + face_diff
     FACE v5); si el archivo no tiene ese formato se detiene sin intentar adivinar.
  2. dt00_x64.cpk (texturas comunes de PES 2021) se pasa con --dt00 o se pide por consola
     la primera vez; su ruta queda guardada en la configuracion del usuario y se reutiliza.
     De el extrae una sola vez (cache) eye_new.fmdl, mouth.fmdl, oral_bsm.ftex,
     face_eyelash_alp.ftex, cm_eyes0_def_bsm.ftex y eye_color_sub_00..10.
  3. Si falta face_diff.bin en el mod se pide su ruta (o 'sin' para omitir ojos) y se
     recuerda por cara/mod. Si falta eye_sclera_bsm.ftex se pide su ruta, se puede elegir
     'dt00' (cm_eyes0_def_bsm.ftex) o 'sin'. El color de iris (00..10) se elige siempre:
     --ojos-color o por consola; nunca se adivina.
  4. Ejecuta pes2021_a_p6m.py + fmdl_cabeza.py + p6m_a_runtime.py --pack y escribe un P6M
     FULL validado con todas las piezas (cara+cuero cabelludo soldados, pelo, boca, ojos,
     eyeline, pestañas) en assets/heads/<id>.p6m.

La configuracion se guarda en $XDG_CONFIG_HOME/pes6-recomp/caras_pes2021.json o
~/.config/pes6-recomp/caras_pes2021.json (PES6_CARA_CONFIG=ruta la cambia). La cache de
dt00 va en $XDG_CACHE_HOME/pes6-recomp/pes2021_comun/ (~/.cache si no hay XDG). Con
--cambiar-dt00 se vuelve a pedir el CPK; --sin-prompt falla con el flag que falta en vez
de preguntar (para automatizacion).

Argumentos utiles: --dt00 RUTA, --ojos-color 00..10, --face-diff RUTA, --ojos-sclera RUTA,
--sin-ojos, --sin-pelo, --sin-oral, --sin-detalles, --down N, --escala-xz X, --pitch G
(8 grados por defecto; --pitch 0 si el mod ya mira al frente; se recuerda por cara),
--piel-tono 0..3 (0 blanca, 1 triguena, 2 morena, 3 negra: recolorea solo la piel al tono
PES 6 elegido, conservando labios, pelo, ojos, cejas, barba y detalles finos),
--bajar-dientes-superiores U / --bajar-dientes-inferiores U (unidades de cara del juego/P6M).
"""
import argparse
import glob
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

AQUI = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(AQUI)
sys.path.insert(0, TOOLS)
sys.path.insert(0, AQUI)
sys.path.insert(0, os.path.join(TOOLS, "p6m"))

import face_diff as FD  # noqa: E402
import ftex_png as FTEX  # noqa: E402
import p6m_lib as P6M  # noqa: E402
import pes2021_cpk as CPK  # noqa: E402
import pes2021_fpk as FPK  # noqa: E402


def config_path():
    p = os.environ.get("PES6_CARA_CONFIG")
    if p:
        return os.path.abspath(os.path.expanduser(p))
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = xdg if xdg else os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "pes6-recomp", "caras_pes2021.json")


def carga_config():
    p = config_path()
    try:
        with open(p, "r", encoding="utf-8") as f:
            d = json.load(f)
        if not isinstance(d, dict):
            return {}
        if not isinstance(d.get("caras"), dict):
            d["caras"] = {}
        return d
    except Exception:
        return {"caras": {}}


def guarda_config(cfg):
    p = config_path()
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(cfg, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, p)


def pregunta(msg):
    try:
        return input(msg).strip().strip('"').strip("'")
    except EOFError:
        raise SystemExit("\nFalta un dato y no hay entrada interactiva; pasa la ruta con el flag indicado.")


def busca_coincidencias(root, nombre):
    hits = []
    for dp, _, files in os.walk(root):
        if nombre in files:
            hits.append(os.path.join(dp, nombre))
    if len(hits) > 1:
        # Si el mod trae copias de varias ediciones, prefiere la carpeta 2021/2020/2019.
        for anio in ("2021", "2020", "2019"):
            pref = [h for h in hits if (os.sep + anio + os.sep) in h.replace("\\", "/")]
            if len(pref) == 1:
                return pref
            if pref:
                hits = pref
    return sorted(hits)


def es_cpk(path):
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"CPK "
    except OSError:
        return False


def es_fmdl(path):
    try:
        with open(path, "rb") as f:
            return f.read(4) == b"FMDL"
    except OSError:
        return False


def es_ftex(path):
    try:
        d = open(path, "rb").read()
        FTEX.cabecera(d)
        return True
    except Exception:
        return False


def es_face_diff(path):
    try:
        FD.lee(path)
        return True
    except BaseException:
        return False


def valida_dt00(path):
    # La cabecera CPK se comprueba aqui; extrae_dt00 valida el contenido de PES 2021 una vez
    # (y deja cache para las siguientes caras).
    return os.path.isfile(path) and es_cpk(path)


def cache_dir(dt00):
    st = os.stat(dt00)
    key = hashlib.sha1(("%s|%d|%d" % (os.path.abspath(dt00), st.st_size, st.st_mtime_ns)).encode()).hexdigest()[:16]
    xdg = os.environ.get("XDG_CACHE_HOME")
    base = xdg if xdg else os.path.join(os.path.expanduser("~"), ".cache")
    d = os.path.join(base, "pes6-recomp", "pes2021_comun", key)
    return d, key


def extrae_dt00(dt00):
    cdir, key = cache_dir(dt00)
    okfile = os.path.join(cdir, ".ok")
    cols = sorted(glob.glob(os.path.join(cdir, "eye_color_sub_*.ftex")))
    req = ["eye_new.fmdl", "mouth.fmdl", "oral_bsm.ftex", "face_eyelash_alp.ftex",
           "cm_eyes0_def_bsm.ftex"]
    if os.path.exists(okfile) and cols and all(os.path.isfile(os.path.join(cdir, x)) for x in req):
        return cdir
    print("Extrayendo datos comunes de %s ..." % dt00)
    os.makedirs(cdir, exist_ok=True)
    d, hdr, rows, add = CPK.read_cpk(dt00)
    fijos = {"oral_bsm.ftex", "face_eyelash_alp.ftex", "cm_eyes0_def_bsm.ftex"}
    escritos = set()
    common_fpk = None
    for r in rows:
        base = str(r.get("FileName", ""))
        path = os.path.join(str(r.get("DirName", "")), base).replace("\\", "/")
        low = path.lower()
        off = add + int(r["FileOffset"])
        sz = int(r["FileSize"])
        datos = None
        if base == "common_package.fpk":
            datos = d[off:off + sz]
            if datos[:8] == b"CRILAYLA":
                datos = CPK.crilayla(datos)
            common_fpk = os.path.join(cdir, "_common_package.fpk")
            open(common_fpk, "wb").write(datos)
        elif base in fijos and "sourceimages" in low:
            datos = d[off:off + sz]
        elif base.startswith("eye_color_sub_") and base.endswith(".ftex") and "sourceimages" in low:
            datos = d[off:off + sz]
        if datos is not None and base not in ("common_package.fpk",):
            open(os.path.join(cdir, base), "wb").write(datos)
            escritos.add(base)
    if common_fpk:
        for name, _off, _sz, _fl, data in FPK.entries(common_fpk):
            base = name.split("/")[-1]
            if base in ("eye_new.fmdl", "mouth.fmdl"):
                open(os.path.join(cdir, base), "wb").write(data)
                escritos.add(base)
        try:
            os.unlink(common_fpk)
        except OSError:
            pass
    faltan = [x for x in req if x not in escritos]
    cols = glob.glob(os.path.join(cdir, "eye_color_sub_*.ftex"))
    if faltan or not cols:
        raise SystemExit("dt00_x64.cpk no contiene los ficheros comunes esperados de PES 2021; faltan: %s" %
                         ", ".join(faltan + ([] if cols else ["eye_color_sub_*.ftex"])))
    open(okfile, "w").write(key + "\n")
    return cdir


def pide_dt00(cfg, a):
    if a.dt00:
        p = os.path.abspath(os.path.expanduser(a.dt00))
        if not valida_dt00(p):
            raise SystemExit("--dt00 no es un dt00_x64.cpk valido de PES 2021: %s" % p)
        cfg["dt00"] = p
        guarda_config(cfg)
        return p
    guardado = cfg.get("dt00", "")
    if not a.cambiar_dt00 and guardado and os.path.isfile(guardado) and valida_dt00(guardado):
        return guardado
    if guardado and not a.cambiar_dt00:
        print("aviso: el dt00 guardado ya no existe o no sirve: %s" % guardado, file=sys.stderr)
    if a.sin_prompt:
        raise SystemExit("falta dt00_x64.cpk; pasa --dt00 RUTA (o quita --sin-prompt para que lo pida)")
    while True:
        r = pregunta("Indica la ruta de dt00_x64.cpk de PES 2021: ")
        if not r:
            continue
        p = os.path.abspath(os.path.expanduser(r))
        if valida_dt00(p):
            cfg["dt00"] = p
            guarda_config(cfg)
            print("dt00 guardado en la configuracion: %s" % p)
            return p
        print("No es un dt00_x64.cpk valido de PES 2021: %s" % p)


def pide_archivo(cfg, a, id_, mod_abs, clave, que, flag, validador, permitir_dt00=None, permitir_sin=False):
    cara = cfg["caras"].get(str(id_), {})
    guardado = cara.get(clave, "")
    if not a.cambiar_archivos and guardado and cara.get("mod") == mod_abs and os.path.isfile(guardado) \
            and validador(guardado):
        return guardado
    if a.sin_prompt:
        extra = " (o --sin-ojos)" if permitir_sin and clave != "face_diff" else ""
        raise SystemExit("falta %s; pasa %s RUTA%s" % (que, flag, extra))
    while True:
        msg = "Falta %s. Indica su ruta" % que
        if permitir_sin:
            msg += " (o escribe 'sin' para omitir ojos)"
        if permitir_dt00:
            msg += " (o escribe 'dt00' para usar cm_eyes0_def_bsm.ftex de dt00)"
        r = pregunta(msg + ": ")
        if not r:
            continue
        low = r.lower()
        if low in ("sin", "no", "omitir", "-") and permitir_sin:
            return None
        if low in ("dt00", "comun", "común") and permitir_dt00:
            p = os.path.join(permitir_dt00, "cm_eyes0_def_bsm.ftex")
            if os.path.isfile(p):
                return p
            print("No encuentro %s en la cache de dt00" % p)
            continue
        if low in ("dt00", "comun", "común") and permitir_sin and not permitir_dt00:
            return None
        p = os.path.abspath(os.path.expanduser(r))
        if os.path.isfile(p) and validador(p):
            return p
        print("Archivo no valido: %s" % p)


def elige_anios(cfg, a, id_, mod_abs, fd_path):
    """Obtiene face_diff del mod o guardado, o lo pide al usuario. Devuelve ruta o None."""
    if a.face_diff:
        p = os.path.abspath(os.path.expanduser(a.face_diff))
        if not es_face_diff(p):
            raise SystemExit("--face-diff no es un face_diff.bin FACE v5 valido: %s" % p)
        cfg["caras"].setdefault(str(id_), {})["face_diff"] = p
        cfg["caras"][str(id_)]["mod"] = mod_abs
        guarda_config(cfg)
        return p
    hits = busca_coincidencias(mod_abs, "face_diff.bin")
    if len(hits) == 1 and es_face_diff(hits[0]):
        cara = cfg["caras"].setdefault(str(id_), {})
        cara["face_diff"] = os.path.abspath(hits[0])
        cara["mod"] = mod_abs
        guarda_config(cfg)
        return os.path.abspath(hits[0])
    if len(hits) > 1:
        if a.sin_prompt:
            raise SystemExit("hay varios face_diff.bin en el mod; pasa --face-diff RUTA")
        print("Hay varios face_diff.bin en el mod:")
        for h in hits:
            print("  %s" % h)
        while True:
            r = pregunta("Elige la ruta de face_diff.bin: ")
            if not r:
                continue
            p = os.path.abspath(os.path.expanduser(r))
            if os.path.isfile(p) and es_face_diff(p):
                cfg["caras"].setdefault(str(id_), {})["face_diff"] = p
                cfg["caras"][str(id_)]["mod"] = mod_abs
                guarda_config(cfg)
                return p
            print("face_diff.bin no valido: %s" % p)
    p = pide_archivo(cfg, a, id_, mod_abs, "face_diff", "face_diff.bin del mod", "--face-diff",
                     es_face_diff, permitir_sin=True)
    if p:
        cara = cfg["caras"].setdefault(str(id_), {})
        cara["face_diff"] = p
        cara["mod"] = mod_abs
        guarda_config(cfg)
    return p


def ojos_visibles(fd_path):
    fd = FD.lee(fd_path)
    for lado, clave in (("L", "eyeL"), ("R", "eyeR")):
        pos = fd[clave]
        if FD.EYE_ORIGINS[lado][1] + pos[0] >= 0.0:
            return True
    return False


def elige_sclera(cfg, a, id_, mod_abs, cdir, fd_path):
    """Devuelve ruta de eye_sclera_bsm.ftex (o None si se omiten los ojos)."""
    if a.ojos_sclera:
        p = os.path.abspath(os.path.expanduser(a.ojos_sclera))
        if not es_ftex(p):
            raise SystemExit("--ojos-sclera no es un FTEX valido: %s" % p)
        cfg["caras"].setdefault(str(id_), {})["ojos_sclera"] = p
        cfg["caras"][str(id_)]["mod"] = mod_abs
        guarda_config(cfg)
        return p
    hits = busca_coincidencias(mod_abs, "eye_sclera_bsm.ftex")
    if len(hits) == 1 and es_ftex(hits[0]):
        p = os.path.abspath(hits[0])
        cfg["caras"].setdefault(str(id_), {})["ojos_sclera"] = p
        cfg["caras"][str(id_)]["mod"] = mod_abs
        guarda_config(cfg)
        return p
    if len(hits) > 1:
        if a.sin_prompt:
            raise SystemExit("hay varios eye_sclera_bsm.ftex en el mod; pasa --ojos-sclera RUTA")
        print("Hay varios eye_sclera_bsm.ftex en el mod:")
        for h in hits:
            print("  %s" % h)
        while True:
            r = pregunta("Elige la ruta de eye_sclera_bsm.ftex: ")
            if not r:
                continue
            p = os.path.abspath(os.path.expanduser(r))
            if os.path.isfile(p) and es_ftex(p):
                cfg["caras"].setdefault(str(id_), {})["ojos_sclera"] = p
                cfg["caras"][str(id_)]["mod"] = mod_abs
                guarda_config(cfg)
                return p
            print("FTEX no valido: %s" % p)
    p = pide_archivo(cfg, a, id_, mod_abs, "ojos_sclera", "eye_sclera_bsm.ftex del mod",
                     "--ojos-sclera", es_ftex, permitir_dt00=cdir, permitir_sin=True)
    if p:
        cara = cfg["caras"].setdefault(str(id_), {})
        cara["ojos_sclera"] = p
        cara["mod"] = mod_abs
        guarda_config(cfg)
    return p


def elige_color(cfg, a, id_, mod_abs, cdir):
    opciones = {}
    for p in sorted(glob.glob(os.path.join(cdir, "eye_color_sub_*.ftex"))):
        stem = os.path.splitext(os.path.basename(p))[0]
        resto = stem[len("eye_color_sub_"):]
        try:
            idx = int(resto.split("_", 1)[0])
        except ValueError:
            continue
        opciones[idx] = (stem, p)
    if not opciones:
        raise SystemExit("no hay eye_color_sub_XX.ftex en la cache de dt00")
    def resolver(txt):
        t = txt.strip().lower()
        if t in opciones:
            return opciones[int(t)]
        for idx, (stem, p) in opciones.items():
            if t in (str(idx), "%02d" % idx, stem.lower(), stem.lower()[len("eye_color_sub_"):],
                     stem.lower()[len("eye_color_sub_"):].split("_", 1)[-1]) or t == str(idx).zfill(2):
                return (stem, p)
        return None
    if a.ojos_color is not None:
        r = resolver(str(a.ojos_color))
        if not r:
            raise SystemExit("--ojos-color no valido: %s (valores 0..%d o nombre)" %
                             (a.ojos_color, max(opciones)))
        cfg["caras"].setdefault(str(id_), {})["ojos_color"] = r[0]
        cfg["caras"][str(id_)]["mod"] = mod_abs
        guarda_config(cfg)
        return r
    cara = cfg["caras"].get(str(id_), {})
    if not a.cambiar_archivos and cara.get("mod") == mod_abs and cara.get("ojos_color"):
        r = resolver(str(cara["ojos_color"]))
        if r:
            return r
    if a.sin_prompt:
        raise SystemExit("falta --ojos-color (00..%02d)" % max(opciones))
    print("Color de iris (eye_color_sub_XX de dt00):")
    for idx in sorted(opciones):
        stem = opciones[idx][0]
        print("  %2d  %s" % (idx, stem[len("eye_color_sub_"):]))
    while True:
        r = resolver(pregunta("Elige indice o nombre: "))
        if r:
            cfg["caras"].setdefault(str(id_), {})["ojos_color"] = r[0]
            cfg["caras"][str(id_)]["mod"] = mod_abs
            guarda_config(cfg)
            return r
        print("Color no valido.")


def ejecuta(cmd, que):
    p = subprocess.run(cmd, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if p.returncode != 0:
        sys.stderr.write(p.stdout)
        raise SystemExit("%s fallo (codigo %d)" % (que, p.returncode))
    return p.stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mod", help="carpeta del mod de cara PES 2019/2020/2021 descomprimido")
    ap.add_argument("--id", type=int, required=True, help="id del jugador (nombre de assets/heads/<id>.p6m)")
    ap.add_argument("--salida", required=True, help="P6M FULL de salida (p.ej. assets/heads/1475.p6m)")
    ap.add_argument("--dt00", help="dt00_x64.cpk de PES 2021 (se pide y se guarda si falta)")
    ap.add_argument("--cambiar-dt00", action="store_true", help="ignora el dt00 guardado y lo pide")
    ap.add_argument("--ojos-color", help="color de iris 00..10 o nombre (p.ej. 01_brown); si falta se pregunta")
    ap.add_argument("--face-diff", help="face_diff.bin explicito (si falta en el mod se pide)")
    ap.add_argument("--ojos-sclera", help="eye_sclera_bsm.ftex explicito (si falta en el mod se pide)")
    ap.add_argument("--cambiar-archivos", action="store_true",
                    help="ignora rutas guardadas de face_diff/ojos/color para esta cara")
    ap.add_argument("--sin-ojos", action="store_true", help="no incluir globos oculares")
    ap.add_argument("--sin-pelo", action="store_true")
    ap.add_argument("--sin-oral", action="store_true")
    ap.add_argument("--sin-detalles", action="store_true", help="sin eyeline/pestañas/oclusion")
    ap.add_argument("--down", type=float, help="bajada de la cara al cuello (16 por defecto)")
    ap.add_argument("--escala-xz", type=float, help="escala horizontal (0.94 por defecto)")
    ap.add_argument("--pitch", type=float, help="giro de cabeceo en grados (8.0 por defecto; 0 sin giro); se recuerda por cara")
    ap.add_argument("--piel-tono", type=int, choices=(0, 1, 2, 3),
                    help="tono de piel PES 6 (0 blanca, 1 triguena, 2 morena, 3 negra) aplicado "
                         "solo a la piel de la textura; conserva labios, pelo, ojos, cejas, barba "
                         "y detalles finos (por defecto no se toca)")
    ap.add_argument("--bajar-dientes-superiores", type=float,
                    help="desplaza hacia abajo los dientes superiores del oral.fmdl, en unidades de "
                         "cara del juego/P6M; si se omite usa el preset de la cara oficial (30 u en Ronaldinho 134845/141591)")
    ap.add_argument("--bajar-dientes-inferiores", type=float,
                    help="desplaza hacia abajo los dientes inferiores del oral.fmdl, en unidades de "
                         "cara del juego/P6M; si se omite usa el preset de la cara oficial (10 u en Ronaldinho 134845/141591)")
    ap.add_argument("--sin-auto-ajuste", action="store_true",
                    help="no ajustar automaticamente down/escala/offset al aro del cuello")
    ap.add_argument("--sin-solapa-cuello", action="store_true",
                    help="no anadir el labio interno oculto que cubre grietas del cuello")
    ap.add_argument("--sin-prompt", action="store_true",
                    help="no preguntar por consola: falla si falta un archivo o dato")
    a = ap.parse_args()

    if not os.path.isdir(a.mod):
        raise SystemExit("no es una carpeta de mod: %s" % a.mod)
    mod_abs = os.path.abspath(a.mod)
    cfg = carga_config()

    # Giro de cabeceo: 8 grados por defecto (Falcao 2012); se puede fijar por cara con
    # --pitch (p. ej. --pitch 0 si el mod ya viene al frente, como Valderrama) y queda
    # recordado en la configuracion para las siguientes conversiones del mismo id/mod.
    pitch = None
    cara_cfg = cfg["caras"].get(str(a.id), {})
    if a.pitch is not None:
        pitch = float(a.pitch)
        cfg["caras"].setdefault(str(a.id), {})["pitch"] = pitch
        cfg["caras"][str(a.id)]["mod"] = mod_abs
        guarda_config(cfg)
    elif not a.cambiar_archivos and cara_cfg.get("mod") == mod_abs and "pitch" in cara_cfg:
        pitch = float(cara_cfg["pitch"])

    # Validacion del tipo de cara: PES 2019/2020/2021 = FMDL/FTEX + face_diff FACE v5.
    faces = busca_coincidencias(mod_abs, "face_high.fmdl")
    if not faces:
        raise SystemExit("no es una cara PES 2019/2020/2021: falta face_high.fmdl en %s" % mod_abs)
    face = faces[0] if len(faces) == 1 else None
    if face is None:
        raise SystemExit("varios face_high.fmdl en %s; deja solo el de PES 2019/2020/2021" % mod_abs)
    if not es_fmdl(face):
        raise SystemExit("face_high.fmdl no es un FMDL de PES 2019/2020/2021: %s" % face)
    piel_hits = busca_coincidencias(mod_abs, "face_bsm_alp.ftex")
    if not piel_hits:
        raise SystemExit("no es una cara PES 2019/2020/2021 completa: falta face_bsm_alp.ftex en %s" % mod_abs)
    if len(piel_hits) > 1:
        raise SystemExit("varios face_bsm_alp.ftex en el mod; deja solo el de la cara a convertir")
    if not es_ftex(piel_hits[0]):
        raise SystemExit("face_bsm_alp.ftex no es un FTEX valido: %s" % piel_hits[0])

    dt00 = pide_dt00(cfg, a)
    cdir = extrae_dt00(dt00)

    omitir_ojos = bool(a.sin_ojos)
    face_diff = None
    ojos_sclera = None
    color = None
    if not omitir_ojos:
        face_diff = elige_anios(cfg, a, a.id, mod_abs, a.face_diff)
        if not face_diff:
            omitir_ojos = True
            print("Sin face_diff: se omiten los ojos (no se supone su posicion).")
        elif not ojos_visibles(face_diff):
            omitir_ojos = True
            print("face_diff oculta los ojos: se omiten los globos.")
        else:
            ojos_sclera = elige_sclera(cfg, a, a.id, mod_abs, cdir, face_diff)
            if not ojos_sclera:
                omitir_ojos = True
                print("Sin eye_sclera: se omiten los ojos.")
            else:
                color = elige_color(cfg, a, a.id, mod_abs, cdir)

    # Boca: si el mod no trae oral.fmdl se usa la boca comun de dt00 (mouth.fmdl).
    oral_mod = busca_coincidencias(mod_abs, "oral.fmdl")
    oral_comun = os.path.join(cdir, "mouth.fmdl")
    oral_arg = None
    if not a.sin_oral:
        if len(oral_mod) == 1:
            oral_arg = oral_mod[0]
        elif len(oral_mod) > 1:
            raise SystemExit("varios oral.fmdl en el mod")
        elif os.path.isfile(oral_comun):
            oral_arg = oral_comun

    salida = os.path.abspath(os.path.expanduser(a.salida))
    os.makedirs(os.path.dirname(salida) or ".", exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="pes2021_cara_") as tmp:
        cabeza = os.path.join(tmp, "cabeza.p6m")
        cmd = [sys.executable, os.path.join(AQUI, "pes2021_a_p6m.py"), mod_abs, cabeza,
               "--ojos-fmdl", os.path.join(cdir, "eye_new.fmdl"),
               "--pestanas-ftex", os.path.join(cdir, "face_eyelash_alp.ftex"),
               "--oral-ftex", os.path.join(cdir, "oral_bsm.ftex")]
        if oral_arg:
            cmd += ["--oral-fmdl", oral_arg]
        if omitir_ojos:
            cmd.append("--sin-ojos")
        else:
            cmd += ["--ojos-ftex", ojos_sclera, "--ojos-color-ftex", color[1],
                    "--face-diff", face_diff]
        if a.sin_pelo:
            cmd.append("--sin-pelo")
        if a.sin_oral:
            cmd.append("--sin-oral")
        if a.sin_detalles:
            cmd.append("--sin-detalles")
        if a.down is not None:
            cmd += ["--down", str(a.down)]
        if a.escala_xz is not None:
            cmd += ["--escala-xz", str(a.escala_xz)]
        if pitch is not None:
            cmd += ["--pitch", str(pitch)]
        if a.piel_tono is not None:
            cmd += ["--piel-tono", str(a.piel_tono)]
        if a.bajar_dientes_superiores is not None:
            cmd += ["--bajar-dientes-superiores", str(a.bajar_dientes_superiores)]
        if a.bajar_dientes_inferiores is not None:
            cmd += ["--bajar-dientes-inferiores", str(a.bajar_dientes_inferiores)]
        if a.sin_auto_ajuste:
            cmd.append("--sin-auto-ajuste")
        if a.sin_solapa_cuello:
            cmd.append("--sin-solapa-cuello")
        sal = ejecuta(cmd, "pes2021_a_p6m.py")
        pack = os.path.join(tmp, "cara.p6m")
        sal2 = ejecuta([sys.executable, os.path.join(AQUI, "p6m_a_runtime.py"), cabeza,
                        "--pack", pack], "p6m_a_runtime.py --pack")
        for linea in (sal + "\n" + sal2).splitlines():
            if any(k in linea for k in ("auto-ajuste", "ajuste del cuello", "verificacion",
                                        "costuras de piel", "solapa cuello", "tono de piel")):
                print("  " + linea.strip())
        m = P6M.read_p6m_file(pack)
        if not any(str(x.get("name", "")) == "cara" for x in m.get("materials", [])):
            raise SystemExit("el pack generado no contiene la pieza cara")
        shutil.copyfile(pack, salida)
        # Resumen final
        print("Cara %d -> %s" % (a.id, salida))
        print("  %d vertices, %d triangulos, %d materiales (%s), %d texturas, %d morphs, %d B" % (
            len(m["vertices"]), len(m["indices"]) // 3, len(m.get("materials", [])),
            ", ".join(str(x.get("name", "?")) for x in m.get("materials", [])),
            len(m.get("textures", [])), len(m.get("morphs", [])), os.path.getsize(salida)))
        if not omitir_ojos and color:
            print("  ojos: %s + %s ; face_diff=%s" % (
                os.path.basename(ojos_sclera), color[0], face_diff))
        else:
            print("  ojos omitidos")
        if pitch is not None:
            print("  pitch: %.1f grados" % pitch)
        if a.piel_tono is not None:
            print("  piel: tono PES6 %d" % a.piel_tono)
        print("  config: %s ; dt00 cache: %s" % (config_path(), cdir))
    return 0


if __name__ == "__main__":
    sys.exit(main())
