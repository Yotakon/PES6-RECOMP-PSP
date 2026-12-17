#!/usr/bin/env python3
"""Convierte un estadio de PES 6 PS2 en una entrada de estadio de PSP (stad1_main.bin) para
que lo cargue directamente el motor del juego (docs/65-carga-directa-estadio-psp.md).

Uso:
  psp_stadium.py build --ps2-afs 0_text.afs PS2 --psp-template ULES00476.iso|0_text.afs PSP
                       --ko ENTRADA_MODELO_PS2 --output SALIDA.bin
  psp_stadium.py template --psp-template FUENTE --output plantilla_9581_9583.afs

  --ps2-afs        0_text.afs de PS2 (AFS\\0); el modelo del estadio es tabla[6*estadio]+8.
  --psp-template   0_text.afs de PSP o la ISO de PSP (se extraen las entradas 9581 y 9583).
  --ko             entrada del modelo del estadio en el 0_text.afs de PS2 (p. ej. 7499
                   para PS2 02 Catalonia Stadium / Nou Camp: grupo 7491, modelo base+8).
  --output         stad1_main.bin convertido, con presupuesto de memoria de PSP
                   (1 235 000 B descomprimidos y 300 000 B de archivo; baja el nivel de
                   publico y, si hace falta, quita vallas como en pes6-kitserver).

El conversor usa las herramientas de pes6-kitserver (estadio_vif/estadio_gpu/estadio_tex/
estadio_armar/estadio_params) y las adapta a este repositorio. La conversión es equivalente
a la que probó pes6-kitserver en PPSSPPHeadless: geometria VIF PS2 -> listas de GPU PSP,
campo subdividido (4@330) y capa del corte (5@1400), texturas PS2 a 4 bits con swizzle y
mipmaps, publico en las ranuras 14-17, vallas en 21/7, luz horneada y bloque de clima PS2.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

AQUI = os.path.dirname(os.path.abspath(__file__))
ESTADIO_DIR = os.path.join(AQUI, "estadio")
SECTOR = 2048

LIMITE_MEMORIA = 1235000      # suma de los bloques descomprimidos del stadium bin
LIMITE_ARCHIVO = 300000       # archivo stad1_main.bin (limite practico de las pruebas PSP)
NIVELES = ["3,3,3,3", "3,3,3,2", "3,3,2,2", "3,2,2,2", "2,2,2,2", "2,2,2,1",
           "2,1,1,1", "1,1,1,1", "0,0,0,0", None]


def _iso_extent(iso, path):
    """(offset, tamano) de un archivo dentro de una ISO9660."""
    with open(iso, "rb") as f:
        f.seek(16 * SECTOR)
        pvd = f.read(SECTOR)
        if len(pvd) < 200 or pvd[1:6] != b"CD001":
            raise ValueError("%s: no es una ISO9660" % iso)
        lba, ln = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
        for part in path.split("/"):
            found = None
            for s in range(0, ln, SECTOR):
                f.seek(lba * SECTOR + s)
                sec = f.read(SECTOR)
                o = 0
                while o < SECTOR and o < len(sec) and sec[o]:
                    r = sec[o:o + sec[o]]
                    name = r[33:33 + r[32]].decode("latin-1").split(";")[0].rstrip(".")
                    if name.upper() == part.upper():
                        found = struct.unpack_from("<I", r, 2)[0], struct.unpack_from("<I", r, 10)[0]
                        break
                    o += sec[o]
                if found:
                    break
            if not found:
                raise ValueError("%s: no encuentro %s" % (iso, path))
            lba, ln = found
        return lba * SECTOR, ln


def _afs_source_extent(source):
    """(archivo, offset_base, tamano) de un 0_text.afs de PSP o de una ISO que lo contiene."""
    if source.lower().endswith(".iso"):
        off, size = _iso_extent(source, "PSP_GAME/USRDIR/0_text.afs")
        return source, off, size
    return source, 0, os.path.getsize(source)


def _afx_read(source, entry):
    """Lee la entrada `entry` de un 0_text.afs de PSP (tabla de sectores) o de su ISO."""
    path, base, _size = _afs_source_extent(source)
    with open(path, "rb") as f:
        f.seek(base + 8 * entry)
        h = f.read(8)
        if len(h) != 8:
            raise ValueError("tabla AFS corta (entrada %d)" % entry)
        sector, count = struct.unpack("<II", h)
        if not sector or not count:
            raise ValueError("entrada %d vacia en el 0_text.afs de PSP" % entry)
        f.seek(base + sector * SECTOR)
        data = f.read(count * SECTOR)
        if len(data) != count * SECTOR:
            raise ValueError("entrada %d corta en el 0_text.afs de PSP" % entry)
        return data


def make_template(psp_source, output):
    """Extrae las entradas 9581 y 9583 del 0_text.afs de PSP a un AFS minimo que usan las
    herramientas de conversion como plantilla (solo necesitan esas dos entradas)."""
    ent = {k: _afx_read(psp_source, k) for k in (9581, 9583)}
    tabla = bytearray(0x30 * SECTOR)
    cuerpo = bytearray()
    sector = 0x30
    for k, data in ent.items():
        count = (len(data) + SECTOR - 1) // SECTOR
        struct.pack_into("<II", tabla, 8 * k, sector, count)
        cuerpo += data + b"\0" * (count * SECTOR - len(data))
        sector += count
    with open(output, "wb") as f:
        f.write(tabla)
        f.write(cuerpo)
    return output


def _ps2_model_entry(ps2_afs, ko):
    """Bytes de la entrada ko del 0_text.afs de PS2 (AFS\\0)."""
    with open(ps2_afs, "rb") as f:
        magic, n = struct.unpack("<4sI", f.read(8))
        if magic != b"AFS\0":
            raise ValueError("%s: no es un 0_text.afs de PS2 (AFS\\0)" % ps2_afs)
        if ko < 0 or ko >= n:
            raise ValueError("entrada PS2 %d fuera de rango (%d)" % (ko, n))
        f.seek(8 + 8 * ko)
        off, size = struct.unpack("<II", f.read(8))
        f.seek(off)
        return f.read(size)


def _occupied_slots(ps2_afs, ko):
    """Ranuras del bloque 2 (modelos) que el estadio PS2 ocupa."""
    raw = _ps2_model_entry(ps2_afs, ko)
    if len(raw) < 0x60:
        raise ValueError("entrada PS2 corta")
    used = struct.unpack_from("<I", raw, 4)[0]
    c = raw[0x20:]
    if struct.unpack_from("<II", c, 0)[0] != 5:
        raise ValueError("contenedor de bloques no valido")
    offs = list(struct.unpack_from("<5I", c, 8))
    fin = used - 0x20 if used else len(c)
    b = c[offs[2]:fin]
    comp, orig = struct.unpack_from("<II", b, 4)
    dec = zlib.decompress(b[0x20:0x20 + comp])
    if orig and len(dec) != orig:
        raise ValueError("bloque 2 descomprimido raro")
    n = struct.unpack_from("<I", dec, 0)[0]
    offs = list(struct.unpack_from("<%dI" % n, dec, 8))
    nz = sorted(set(o for o in offs if o))
    out = []
    for i, o in enumerate(offs):
        if not o:
            continue
        nxt = [q for q in nz if q > o]
        if (nxt[0] if nxt else len(dec)) > o:
            out.append(i)
    return out


def _measure(path):
    """(bytes descomprimidos de los 5 bloques, bytes del archivo)."""
    d = open(path, "rb").read()
    used = struct.unpack_from("<I", d, 4)[0]
    c = d[0x20:]
    offs = list(struct.unpack_from("<5I", c, 8))
    mem = 0
    for i in range(5):
        fin = offs[i + 1] if i < 4 else used - 0x20
        b = c[offs[i]:fin]
        if i < 4:
            comp, orig = struct.unpack_from("<II", b, 4)
            dec = zlib.decompress(b[0x20:0x20 + comp])
            mem += len(dec)
        else:
            mem += len(b)
    return mem, len(d)


def _set_weather_params(env, path, ko):
    r = subprocess.run([sys.executable, os.path.join(ESTADIO_DIR, "estadio_params.py"), path, str(ko), path],
                       capture_output=True, text=True, env=env)
    if r.returncode != 0:
        raise RuntimeError("estadio_params.py: %s" % (r.stderr.strip() or r.stdout.strip()))


def build_psp_stadium(ps2_afs, psp_source, ko, output, vallas=True, verbose=True):
    """Convierte el estadio PS2 `ko` a `output` (stad1_main.bin de PSP). Devuelve un dict."""
    if not os.path.isfile(ps2_afs):
        raise ValueError("no existe el 0_text.afs de PS2: %s" % ps2_afs)
    if not os.path.isfile(psp_source):
        raise ValueError("no existe la fuente de plantilla PSP: %s" % psp_source)
    ocupadas = _occupied_slots(ps2_afs, ko)
    spec = ",".join({4: "4@330", 5: "5@1400"}.get(s, str(s)) for s in ocupadas)
    tmp = tempfile.mkdtemp(prefix="psp_stadium_")
    try:
        tmpl = make_template(psp_source, os.path.join(tmp, "0_text.afs"))
        env = dict(os.environ)
        env["PES6_DATOS"] = tmp
        env["PES6_PS2_TEXT"] = ps2_afs
        env["PES6_LUZ"] = "1"
        env["PES6_CIELO"] = "4"
        last_err = ""
        # Con vallas primero; se baja el nivel de publico antes de quitarlas (y si aun
        # asi no cabe, se quitan las vallas y se vuelve a probar el mayor publico).
        for use_val in ((True, False) if vallas else (False,)):
            for niv in NIVELES:
                cmd = [sys.executable, os.path.join(ESTADIO_DIR, "estadio_armar.py"),
                       "9583", str(ko), spec, output, "--texturas4", "--podar"]
                quitar = {14, 15, 16, 17} | {s for s in (8, 9, 10, 11, 13) if s not in ocupadas}
                if niv:
                    cmd += ["--publico", niv]
                if use_val:
                    cmd += ["--vallas"]
                else:
                    quitar |= {7, 21}
                cmd += ["--quitar", ",".join(str(q) for q in sorted(quitar))]
                r = subprocess.run(cmd, capture_output=True, text=True, env=env)
                if r.returncode != 0 or not os.path.exists(output):
                    last_err = (r.stderr or r.stdout or "").strip()[-400:]
                    continue
                _set_weather_params(env, output, ko)
                mem, size = _measure(output)
                if mem <= LIMITE_MEMORIA and size <= LIMITE_ARCHIVO:
                    info = dict(ko=ko, ranuras=ocupadas, publico=niv, vallas=use_val,
                                memoria=mem, tam=size)
                    if verbose:
                        print("psp_stadium: ko=%d %s: publico=%s vallas=%s, %d B descomp., %d B archivo" %
                              (ko, output, niv, use_val, mem, size))
                    return info
                last_err = "no cabe (mem %d > %d o archivo %d > %d)" % (
                    mem, LIMITE_MEMORIA, size, LIMITE_ARCHIVO)
        raise RuntimeError("no se pudo convertir el estadio PS2 %d: %s" % (ko, last_err or "desconocido"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="convierte un estadio PS2 a stad1_main.bin de PSP")
    b.add_argument("--ps2-afs", required=True, help="0_text.afs de PS2")
    b.add_argument("--psp-template", required=True, help="0_text.afs de PSP o ISO de PSP")
    b.add_argument("--ko", required=True, type=int, help="entrada del modelo PS2 (base+8)")
    b.add_argument("--output", "-o", required=True, help="stad1_main.bin de salida")
    b.add_argument("--no-vallas", action="store_true", help="no incluir vallas publicitarias")
    t = sub.add_parser("template", help="extrae 9581/9583 a un AFS minimo de plantilla")
    t.add_argument("--psp-template", required=True, help="0_text.afs de PSP o ISO de PSP")
    t.add_argument("--output", "-o", required=True)
    a = ap.parse_args()
    try:
        if a.cmd == "template":
            make_template(a.psp_template, a.output)
            print("plantilla %s" % a.output)
        else:
            build_psp_stadium(a.ps2_afs, a.psp_template, a.ko, a.output, vallas=not a.no_vallas)
    except Exception as e:
        sys.exit("psp_stadium: %s" % e)


if __name__ == "__main__":
    main()
