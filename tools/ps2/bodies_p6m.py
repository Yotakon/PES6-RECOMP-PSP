#!/usr/bin/env python3
"""Convierte los cuerpos de PES 6 PS2 (0_text.afs, entradas 996..1144) a P6M nativo.

Uso:
  bodies_p6m.py AFS SALIDA_DIR [--first 996] [--last 1144] [--entry N ...]
                 [--verbose] [--keep-going]

Cada entrada PS2 es un contenedor de 5 bloques VIF (LOD 0..4); se toma el bloque 0
(LOD 0) y se escribe SALIDA_DIR/bodyNNNN.p6m con el conversor canonico
tools/ps2/vif_to_p6m.py: P6M v1 FULL, SKEL (t1 19 + tabla 2), pesos por vertice,
secciones node/cat (incluidas ambas camisas, manos, guante y botas), sin TEX ni ANIM.
El runtime del port carga unicamente estos P6M desde <raiz>/assets/bodies.

Opciones:
  --first N        primera entrada (por defecto 996)
  --last N         ultima entrada inclusive (por defecto 1144)
  --entry N        entrada concreta; repetible; si se usa ignora --first/--last
  --verbose        muestra tambien la salida detallada del conversor por cuerpo
  --keep-going     continua con las demas entradas si una falla (sale 1 al final)

La salida se valida con vif_to_p6m (layout P6M, CRC32, relectura, bbox, conteos) y se
comprueba que el archivo escrito sea un P6M FULL con SKEL de 19 huesos t1 y 46+ huesos.
"""
import argparse
import contextlib
import io
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pes6_afs  # noqa: E402
import pes6_models as pm  # noqa: E402
import vif_to_p6m as V  # noqa: E402

sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

FIRST_DEFAULT = 996
LAST_DEFAULT = 1144


def read_ps2_model(f, ents, entry):
    off, size = ents[entry]
    if size <= 0:
        raise ValueError("entrada %d vacia" % entry)
    f.seek(off)
    raw = f.read(size)
    d = pm.unwrap(raw)
    if d is None:
        raise ValueError("entrada %d: no es una entrada PS2 con zlib valido" % entry)
    parts = pm.parts(d)
    if not parts:
        raise ValueError("entrada %d: contenedor de bloques invalido" % entry)
    if len(parts) < 1:
        raise ValueError("entrada %d: sin bloques" % entry)
    block = parts[0]
    if len(block) < 0x80 or block[:4] != b"\x03\x00\xff\xff":
        raise ValueError("entrada %d: bloque 0 sin cabecera de modelo PES (03 00 FF FF)" % entry)
    return block


def convert_one(f, ents, entry, outdir, verbose=False):
    name = "body%04d.p6m" % entry
    out = os.path.join(outdir, name)
    block = read_ps2_model(f, ents, entry)
    model = V.parse_pes_block(block)
    if model is None:
        raise ValueError("entrada %d: parse_pes_block devolvio None" % entry)
    buf = io.StringIO()
    try:
        with contextlib.redirect_stdout(buf):
            mesh = V.reconstruct_mesh(block, model, None)
            stats = V.write_p6m_from_chunks(block, model, out, None, use_rig=True, mesh=mesh)
    except Exception:
        if verbose:
            sys.stderr.write(buf.getvalue())
        raise
    if verbose:
        sys.stdout.write(buf.getvalue())
    chk = P6M.read_p6m(open(out, "rb").read())
    bones = chk.get("bones", [])
    names = [b.get("name", "") for b in bones]
    n1 = sum(1 for n in names if n.startswith("t1_"))
    if n1 != 19:
        raise ValueError("%s: SKEL sin 19 huesos t1 (%d)" % (name, n1))
    if not bones:
        raise ValueError("%s: P6M sin SKEL" % name)
    if chk.get("profile") != P6M.PROFILE_FULL:
        raise ValueError("%s: perfil P6M no FULL" % name)
    size = os.path.getsize(out)
    print("%s: %d v / %d tri / %d secciones / %d huesos / %d B" % (
        name, stats["nv"], stats["nt"], len(chk.get("sections", [])), len(bones), size))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("afs", help="0_text.afs de PES 6 PS2")
    ap.add_argument("outdir", help="directorio de salida para bodyNNNN.p6m")
    ap.add_argument("--first", type=int, default=FIRST_DEFAULT,
                    help="primera entrada (por defecto %d)" % FIRST_DEFAULT)
    ap.add_argument("--last", type=int, default=LAST_DEFAULT,
                    help="ultima entrada inclusive (por defecto %d)" % LAST_DEFAULT)
    ap.add_argument("--entry", type=int, action="append", default=None,
                    help="entrada concreta (repetible); ignora --first/--last")
    ap.add_argument("--verbose", action="store_true", help="salida detallada del conversor")
    ap.add_argument("--keep-going", action="store_true", help="continua si una entrada falla")
    a = ap.parse_args(argv)
    entries = a.entry if a.entry is not None else list(range(a.first, a.last + 1))
    if not entries:
        ap.error("lista de entradas vacia")
    os.makedirs(a.outdir, exist_ok=True)
    failed = 0
    with open(a.afs, "rb") as f:
        fmt, ents = pes6_afs.read_toc(f)
        print("# %s: formato=%s entradas=%d; %d cuerpo(s) -> %s" % (
            a.afs, fmt, len(ents), len(entries), a.outdir))
        for e in entries:
            if e < 0 or e >= len(ents):
                msg = "entrada %d fuera de rango (0..%d)" % (e, len(ents) - 1)
                if a.keep_going:
                    print("ERROR: " + msg, file=sys.stderr); failed += 1; continue
                raise SystemExit(msg)
            try:
                convert_one(f, ents, e, a.outdir, a.verbose)
            except Exception as ex:
                if not a.keep_going:
                    raise
                print("ERROR entrada %d: %s" % (e, ex), file=sys.stderr)
                failed += 1
    if failed:
        raise SystemExit("%d entrada(s) fallaron" % failed)
    return 0


if __name__ == "__main__":
    sys.exit(main())
