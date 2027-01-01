#!/usr/bin/env python3
"""Correccion bake-time de la pista raiz de .mot PES 6 PS2 tipo 2.

No copia la raiz de clips antiguos: calcula un desplazamiento constante por clip
a partir del esqueleto P6M y de la malla real de las botas (t1_12/t1_13).

  Y_final(t) = Y_new(t) + (y_ref_target - y_ref_new)

`y_ref_new` es el punto mas bajo de las botas en los cuadros de apoyo/contacto
(mediana/min/percentil configurable; por defecto minimo); `y_ref_target` es el
suelo del esqueleto destino (`floor_y` del P6M en reposo, o un valor explicito).
El desplazamiento es uniforme: conserva caidas, barridas y lanzamientos.

X/Z se tratan aparte con un modo explicito por clip/ID en metadatos:
  auto_delta  - desplazamiento horizontal constante hasta la referencia del
                esqueleto (o xzTarget); conserva el desplazamiento interno.
  locked_zero - fija X=Z=0 en todas las claves (el motor/capsula mueve al
                jugador via .root): evita doble traslacion y pista de hielo.
  legacy_ref  - desplazamiento constante hasta legacyRef (x,z) explicito en
                metadatos; si falta, usa la raiz en reposo del esqueleto.

Uso:
  mot_root_fix.py report --feints DIR --body body.p6m
                       [--modes tools/data/fintas_root_modes.json] [--out DIR]
                       [--only ID ...]
  mot_root_fix.py apply --feints SRC --out DST --body body.p6m
                       [--modes ...] [--legacy] [--copy-sidecars] [--only ID ...]
  mot_root_fix.py legacy-root --new NEW --old OLD --out DST --body body.p6m
                       [--copy-sidecars] [--report DIR] [--only ID ...]

El reporte por clip incluye y_ref_new/y_ref_target, delta Y, modo X/Z, distancia
minima al suelo en cuadros de contacto y outliers (apoyo flotante o penetracion)
antes de exportar. La integracion de exportacion vive en feints_build.py.
"""
import argparse
import csv
import json
import math
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
TOOLS = os.path.join(ROOT, "tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

import fintas_skill as FS  # noqa: E402

MODEL_TO_M = FS.MODEL_SCALE / FS.FIELD_PER_M
M_TO_MODEL = 1.0 / MODEL_TO_M
XZ_MODES = ("auto_delta", "locked_zero", "legacy_ref")
REFERENCE_STATS = ("min", "median", "percentile")
FALLBACK_STATS = ("frame0", "percentile")
DEFAULT_MODES_PATH = os.path.join(ROOT, "tools", "data", "fintas_root_modes.json")


def model_to_m(v):
    return float(v) * MODEL_TO_M


def m_to_model(v):
    return float(v) * M_TO_MODEL


def load_metadata(path=None):
    """Carga metadatos por clip/ID (defaults + clips) y valida modos."""
    p = path or DEFAULT_MODES_PATH
    meta = {"version": 1, "defaults": {}, "clips": {}}
    if p and os.path.isfile(p):
        with open(p, "r", encoding="utf-8") as f:
            meta = json.load(f)
    if not isinstance(meta, dict):
        raise ValueError("%s: metadatos no son un objeto JSON" % p)
    defaults = dict(meta.get("defaults", {}))
    clips = meta.get("clips", {})
    if not isinstance(clips, dict):
        raise ValueError("%s: 'clips' debe ser un objeto" % p)
    # valores base documentados; los metadatos pueden sobrescribirlos
    base = {
        "xzMode": "auto_delta",
        "yRefTarget": "rest_floor",
        "referenceStat": "min",
        "contactBandM": 0.055,       # misma banda que stance_windows() (docs/95)
        "outlierThresholdM": 0.03,   # umbral de revision del reporte
        "fallbackStat": "frame0",
        "fallbackPercentile": 5.0,
        "xzRefFrame": 0,
    }
    base.update(defaults)
    out = {"version": meta.get("version", 1), "defaults": base, "clips": {}}
    for mid, over in clips.items():
        cfg = dict(base)
        if not isinstance(over, dict):
            raise ValueError("%s: config de %s no es un objeto" % (p, mid))
        cfg.update(over)
        out["clips"][mid] = cfg
    for mid in clips:
        validate_config(out["clips"][mid], "%s:%s" % (p, mid))
    validate_config(base, "%s:defaults" % p)
    return out


def clip_config(metadata, clip_id):
    """Config efectiva de un clip/ID (defaults + override explicito)."""
    defaults = dict(metadata.get("defaults", {}))
    over = metadata.get("clips", {}).get(clip_id)
    if over:
        defaults.update(over)
    validate_config(defaults, clip_id)
    return defaults


def validate_config(cfg, where="config"):
    mode = cfg.get("xzMode", "auto_delta")
    if mode not in XZ_MODES:
        raise ValueError("%s: xzMode invalido %r (use %s)" % (where, mode, ", ".join(XZ_MODES)))
    if cfg.get("referenceStat", "min") not in REFERENCE_STATS:
        raise ValueError("%s: referenceStat invalido %r" % (where, cfg.get("referenceStat")))
    if cfg.get("fallbackStat", "frame0") not in FALLBACK_STATS:
        raise ValueError("%s: fallbackStat invalido %r" % (where, cfg.get("fallbackStat")))
    if not isinstance(cfg.get("contactBandM", 0.055), (int, float)) or cfg["contactBandM"] < 0:
        raise ValueError("%s: contactBandM invalido" % where)
    if not isinstance(cfg.get("outlierThresholdM", 0.03), (int, float)) or cfg["outlierThresholdM"] <= 0:
        raise ValueError("%s: outlierThresholdM invalido" % where)
    cf = cfg.get("contactFrames")
    if cf is not None and (not isinstance(cf, list) or any(not isinstance(x, int) for x in cf)):
        raise ValueError("%s: contactFrames debe ser lista de enteros" % where)
    if "xzTarget" in cfg:
        _parse_xz(cfg["xzTarget"], where + ":xzTarget")
    if "legacyRef" in cfg:
        _parse_xz(cfg["legacyRef"], where + ":legacyRef")


def _parse_xz(v, where):
    if isinstance(v, dict):
        if "x" not in v or "z" not in v:
            raise ValueError("%s: faltan x/z" % where)
        return float(v["x"]), float(v["z"])
    if isinstance(v, (list, tuple)) and len(v) == 2:
        return float(v[0]), float(v[1])
    raise ValueError("%s: use [x, z] o {\"x\":..., \"z\":...}" % where)


def _percentile(vals, p):
    s = sorted(float(v) for v in vals)
    if not s:
        return 0.0
    p = max(0.0, min(100.0, float(p)))
    rank = (len(s) - 1) * p / 100.0
    lo = int(math.floor(rank))
    hi = min(lo + 1, len(s) - 1)
    k = rank - lo
    return s[lo] * (1.0 - k) + s[hi] * k


def foot_lows(keys, rig, foot_mesh):
    """Y minima de la malla real de R/L en cada clave (unidades de modelo P6M), o None."""
    if rig is None or foot_mesh is None:
        return None
    out = []
    for _f, rp, qs in keys:
        glob = FS.pose(rig, (0.0, rp, qs))
        out.append(min(p[1] for foot in ("R", "L")
                       for p in FS.pose_foot_mesh(foot_mesh, foot, glob)))
    return out


def _frame_index(keys, frame, where):
    for i, (f, _rp, _qs) in enumerate(keys):
        if int(round(f)) == int(frame):
            return i
    raise ValueError("%s: frame %r fuera de las claves" % (where, frame))


def apply_root_fix(keys, rig, foot_mesh, cfg, clip_id=""):
    """Aplica el offset vertical uniforme y el modo X/Z; devuelve (keys, report)."""
    validate_config(cfg, clip_id or "clip")
    if not keys:
        raise ValueError("%s: lista de claves vacia" % clip_id)
    lows = foot_lows(keys, rig, foot_mesh)
    n = len(keys)

    # --- referencia vertical y cuadros de apoyo/contacto ---
    explicit = cfg.get("contactFrames")
    if explicit is not None:
        contact_idx = sorted(_frame_index(keys, f, clip_id or "clip") for f in explicit)
        contact_source = "metadata.contactFrames"
    elif lows is not None:
        band_u = m_to_model(cfg.get("contactBandM", 0.055))
        low_min = min(lows)
        contact_idx = [i for i, y in enumerate(lows) if y <= low_min + band_u]
        if not contact_idx:
            contact_idx = [0]
        contact_source = "auto_feet_band"
    else:
        contact_idx = []
        contact_source = "none"

    y_ref_target_spec = cfg.get("yRefTarget", "rest_floor")
    if isinstance(y_ref_target_spec, str):
        if y_ref_target_spec != "rest_floor":
            raise ValueError("%s: yRefTarget desconocido %r" % (clip_id, y_ref_target_spec))
        if foot_mesh is not None:
            y_ref_target = float(foot_mesh["floor_y"])
            y_ref_source = "skeleton_rest_floor"
        elif rig is not None:
            # sin malla de botas: referencia exacta de la raiz en reposo del esqueleto
            y_ref_target = float(rig[0]["t"][1])
            y_ref_source = "skeleton_rest_root_fallback"
        else:
            raise ValueError("%s: yRefTarget rest_floor requiere malla de botas o rig P6M" % clip_id)
    elif isinstance(y_ref_target_spec, (int, float)):
        y_ref_target = float(y_ref_target_spec)
        y_ref_source = "metadata.yRefTarget"
    else:
        raise ValueError("%s: yRefTarget invalido %r" % (clip_id, y_ref_target_spec))

    fallback_used = False
    if lows is not None and contact_idx:
        vals = [lows[i] for i in contact_idx]
        stat = cfg.get("referenceStat", "min")
        if stat == "min":
            y_ref_new = min(vals)
        elif stat == "median":
            s = sorted(vals)
            m = len(s) // 2
            y_ref_new = s[m] if len(s) % 2 else 0.5 * (s[m - 1] + s[m])
        else:
            y_ref_new = _percentile(vals, cfg.get("referencePercentile", 5.0))
        ref_source = "feet_%s" % stat
    else:
        fallback_used = True
        root_ys = [rp[1] for _f, rp, _qs in keys]
        fstat = cfg.get("fallbackStat", "frame0")
        if fstat == "frame0":
            y_ref_new = root_ys[0]
            ref_source = "fallback_frame0"
        else:
            y_ref_new = _percentile(root_ys, cfg.get("fallbackPercentile", 5.0))
            ref_source = "fallback_percentile"
    delta_y = y_ref_target - y_ref_new

    # --- X/Z separado del eje Y ---
    xz_mode = cfg.get("xzMode", "auto_delta")
    ref_idx = int(cfg.get("xzRefFrame", 0))
    if ref_idx < 0 or ref_idx >= n:
        raise ValueError("%s: xzRefFrame %d fuera de 0..%d" % (clip_id, ref_idx, n - 1))
    x_ref_new, z_ref_new = float(keys[ref_idx][1][0]), float(keys[ref_idx][1][2])
    if xz_mode == "locked_zero":
        tx, tz = (0.0, 0.0) if "xzTarget" not in cfg else _parse_xz(cfg["xzTarget"], clip_id)
        xz_source = "zero" if "xzTarget" not in cfg else "metadata.xzTarget"
    elif xz_mode == "legacy_ref":
        if "legacyRef" in cfg:
            tx, tz = _parse_xz(cfg["legacyRef"], clip_id + ":legacyRef")
            xz_source = "metadata.legacyRef"
        else:
            tx, tz = float(rig[0]["t"][0]), float(rig[0]["t"][2])
            xz_source = "skeleton_rest_root"
    else:  # auto_delta
        if "xzTarget" in cfg:
            tx, tz = _parse_xz(cfg["xzTarget"], clip_id + ":xzTarget")
            xz_source = "metadata.xzTarget"
        else:
            tx, tz = float(rig[0]["t"][0]), float(rig[0]["t"][2])
            xz_source = "skeleton_rest_root"
    dx = tx - x_ref_new
    dz = tz - z_ref_new

    fixed = []
    for f, rp, qs in keys:
        x = tx if xz_mode == "locked_zero" else float(rp[0]) + dx
        z = tz if xz_mode == "locked_zero" else float(rp[2]) + dz
        fixed.append((f, [x, float(rp[1]) + delta_y, z], qs))

    # --- reporte de validacion (geometria tras el desplazamiento) ---
    report = {
        "id": clip_id,
        "xzMode": xz_mode,
        "xzRefSource": xz_source,
        "xzTarget": [round(tx, 6), round(tz, 6)],
        "xRefNew": round(x_ref_new, 6),
        "zRefNew": round(z_ref_new, 6),
        "deltaX": round(dx, 6),
        "deltaZ": round(dz, 6),
        "yRefNew": round(y_ref_new, 6),
        "yRefTarget": round(y_ref_target, 6),
        "yRefSource": y_ref_source,
        "referenceStat": cfg.get("referenceStat", "min"),
        "contactBandM": cfg.get("contactBandM", 0.055),
        "outlierThresholdM": cfg.get("outlierThresholdM", 0.03),
        "contactSource": contact_source,
        "referenceSource": ref_source,
        "fallbackUsed": fallback_used,
        "deltaY": round(delta_y, 6),
        "deltaYM": round(model_to_m(delta_y), 5),
        "yRefNewM": round(model_to_m(y_ref_new - y_ref_target), 5),
        "frames": n,
        "contactFrames": [int(round(keys[i][0])) for i in contact_idx],
        "outliers": [],
        "penetrationFrames": [],
        "contactMinGapM": None,
        "contactMaxGapM": None,
        "contactMeanGapM": None,
        "contactMinAbsGapM": None,
        "allMinGapM": None,
        "allMaxGapM": None,
        "verdict": "OK",
    }
    if lows is not None:
        thr = float(cfg.get("outlierThresholdM", 0.03))
        final_lows = [y + delta_y for y in lows]
        gaps_all_m = [model_to_m(y - y_ref_target) for y in final_lows]
        report["allMinGapM"] = round(min(gaps_all_m), 5)
        report["allMaxGapM"] = round(max(gaps_all_m), 5)
        for i, g in enumerate(gaps_all_m):
            if g < -thr:
                report["penetrationFrames"].append({"frame": int(round(keys[i][0])), "gapM": round(g, 5)})
        if contact_idx:
            gaps = [gaps_all_m[i] for i in contact_idx]
            report["contactMinGapM"] = round(min(gaps), 5)
            report["contactMaxGapM"] = round(max(gaps), 5)
            report["contactMeanGapM"] = round(sum(gaps) / len(gaps), 5)
            report["contactMinAbsGapM"] = round(min(abs(g) for g in gaps), 5)
            for i, g in zip(contact_idx, gaps):
                if abs(g) > thr:
                    report["outliers"].append({
                        "frame": int(round(keys[i][0])), "gapM": round(g, 5),
                        "kind": "float" if g > 0 else "penetration"})
        report["outlierCount"] = len(report["outliers"])
        if report["penetrationFrames"]:
            report["verdict"] = "REJECT"
        elif report["outliers"]:
            report["verdict"] = "WARN"
    else:
        report["outlierCount"] = 0
    report["xFinalRange"] = [round(min(k[1][0] for k in fixed), 5), round(max(k[1][0] for k in fixed), 5)]
    report["yFinalRange"] = [round(min(k[1][1] for k in fixed), 5), round(max(k[1][1] for k in fixed), 5)]
    report["zFinalRange"] = [round(min(k[1][2] for k in fixed), 5), round(max(k[1][2] for k in fixed), 5)]
    return fixed, report


def summary_row(r):
    return {
        "id": r["id"], "verdict": r["verdict"], "xzMode": r["xzMode"],
        "deltaY_m": r["deltaYM"], "yRefNew_m": r["yRefNewM"],
        "contactFrames": len(r["contactFrames"]), "contactMinGapM": r["contactMinGapM"],
        "contactMaxGapM": r["contactMaxGapM"], "allMinGapM": r["allMinGapM"],
        "outliers": r["outlierCount"], "referenceSource": r["referenceSource"],
        "contactSource": r["contactSource"],
    }


def write_reports(outdir, reports):
    """Escribe rootfix_report.json (completo) y rootfix_report.csv (resumen)."""
    os.makedirs(outdir, exist_ok=True)
    all_rep = {r["id"]: r for r in reports}
    with open(os.path.join(outdir, "rootfix_report.json"), "w", encoding="utf-8") as f:
        json.dump(all_rep, f, ensure_ascii=False, indent=1)
    rows = [summary_row(r) for r in reports]
    if rows:
        with open(os.path.join(outdir, "rootfix_report.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            w.writeheader()
            for row in rows:
                w.writerow(row)


def read_mot_keys(path, legacy=False):
    """Lee un .mot PES6 PS2 tipo 2 estricto (mismo formato que fintas_skill.read_mot).

    legacy=False: reflexion Y solo en la raiz (convencion de los .mot reconstruidos 30 Hz).
    legacy=True:  reflexion Y en los 19 huesos (convencion de los .mot antiguos 15 Hz;
                  docs/95 §1/§21; el lector antiguo de fintas_skill.py lo hacia asi).
    Devuelve (max_time, [(t, root, [19 quats])])."""
    b = open(path, "rb").read()
    if len(b) < 0x1C:
        raise ValueError("%s: mot truncado" % path)
    anim = struct.unpack_from("<I", b, 0x18)[0]
    if anim < 0x1C or anim + 0x1C > len(b):
        raise ValueError("%s: offset de bloque invalido" % path)
    magic, flags = struct.unpack_from("<II", b, anim)
    if magic != 0x20011119:
        raise ValueError("%s: mot sin magia 0x20011119" % path)
    if ((flags >> 28) & 15) != 2 or not (flags & 2) or (flags & 8):
        raise ValueError("%s: flags 0x%08X no son tipo 2 comprimido" % (path, flags))
    max_time = struct.unpack_from("<f", b, anim + 8)[0]
    if not math.isfinite(max_time) or max_time <= 0.0:
        raise ValueError("%s: max_time invalido" % path)
    table = anim + struct.unpack_from("<I", b, anim + 0x10)[0]
    first = anim + 0x1C
    if table < first + 4 or table + 4 > len(b):
        raise ValueError("%s: tabla de claves fuera del archivo" % path)
    n = struct.unpack_from("<I", b, table)[0]
    if n < 1 or n > 4096 or first + 164 * n != table:
        raise ValueError("%s: %d claves no contiguas hasta la tabla" % (path, n))
    if table + 4 + 8 * n > len(b):
        raise ValueError("%s: tabla de claves truncada" % path)
    times = [0.0] * n
    for j in range(n - 1):
        t, off = struct.unpack_from("<fI", b, table + 4 + 8 * j)
        if off != 0x1C + 164 * j or not math.isfinite(t) or not (t > times[j]):
            raise ValueError("%s: tabla de claves invalida en %d" % (path, j))
        times[j + 1] = float(t)
    st, so = struct.unpack_from("<fI", b, table + 4 + 8 * (n - 1))
    if st != 0.0 or so != 0x1C + 164 * (n - 1):
        raise ValueError("%s: centinela final invalido" % path)
    if abs(times[-1] - max_time) > 1e-5 * max(1.0, max_time):
        raise ValueError("%s: max_time no coincide con la ultima clave" % path)
    keys = []
    for i, t in enumerate(times):
        base = first + 164 * i
        raw = [struct.unpack_from("<4h", b, base)] + [struct.unpack_from("<4h", b, base + 20 + 8 * k)
                                                      for k in range(18)]
        rp = struct.unpack_from("<3f", b, base + 8)
        if not all(math.isfinite(x) for x in rp):
            raise ValueError("%s: posicion de raiz no finita en clave %d" % (path, i))
        qs = []
        for j, v in enumerate(raw):
            q = FS.qnorm([v[0] / 32767.0, v[1] / 32767.0, v[2] / 32767.0, v[3] / 32767.0])
            if j == 0 or legacy:
                q = [-q[0], q[1], -q[2], q[3]]
            qs.append(q)
        keys.append((float(t), [float(rp[0]), -float(rp[1]), float(rp[2])], qs))
    return float(max_time), keys


def patch_mot_root(src, dst, fixed_keys):
    """Copia src a dst cambiando SOLO la posicion de raiz de cada clave (conserva
    header, tiempos, tabla y cuaterniones de raiz/hijos byte a byte)."""
    b = bytearray(open(src, "rb").read())
    anim = struct.unpack_from("<I", b, 0x18)[0]
    table = anim + struct.unpack_from("<I", b, anim + 0x10)[0]
    n = struct.unpack_from("<I", b, table)[0]
    if n != len(fixed_keys):
        raise ValueError("%s: %d claves, se esperaban %d" % (src, n, len(fixed_keys)))
    first = anim + 0x1C
    for i, (_f, rp, _qs) in enumerate(fixed_keys):
        base = first + 164 * i + 8
        struct.pack_into("<3f", b, base, float(rp[0]), -float(rp[1]), float(rp[2]))
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    open(dst, "wb").write(bytes(b))


def _sample_root_position(old_keys, t):
    """Interpola linealmente la posicion de raiz (modelo P6M) del .mot antiguo en t
    segundos; fuera de rango mantiene el primer/ultimo valor (sin extrapolar)."""
    if t <= old_keys[0][0]:
        return [float(x) for x in old_keys[0][1]]
    if t >= old_keys[-1][0]:
        return [float(x) for x in old_keys[-1][1]]
    for (t0, a), (t1, b) in zip(old_keys, old_keys[1:]):
        if t0 <= t <= t1:
            k = (t - t0) / (t1 - t0) if t1 > t0 else 0.0
            return [float(a[j] + (b[j] - a[j]) * k) for j in range(3)]
    return [float(x) for x in old_keys[-1][1]]


def replace_root_with_old(new_keys, old_keys):
    """new_keys: [(t, rp, qs)] del .mot nuevo; old_keys: [(t, rp, qs)] del antiguo.
    Devuelve [(t, old_rp_at_t, new_qs)] conservando rotaciones/tiempos nuevos."""
    old_pos = [(t, rp) for t, rp, _qs in old_keys]
    out = []
    for i, (t, _rp_new, qs) in enumerate(new_keys):
        out.append((i, _sample_root_position(old_pos, t), qs))
    return out


def _mot_to_fps_keys(path):
    """Lee un .mot de 30 Hz y devuelve claves (frame30, root, quats)."""
    _max_time, keys = read_mot_keys(path, legacy=False)
    out = []
    for i, (t, rp, qs) in enumerate(keys):
        f = round(t * FS.MOTION_HZ)
        if abs(t * FS.MOTION_HZ - f) > 1e-3:
            raise ValueError("%s: clave %d no esta a 30 Hz (%g s)" % (path, i, t))
        out.append((int(f), [float(rp[0]), float(rp[1]), float(rp[2])], qs))
    return out


def cmd_report(a):
    feints = a.feints or FS.default_feints()
    body = FS.find_body(a.body)
    rig = FS.read_p6m_rig(body)
    foot_mesh = FS.read_foot_mesh(body, rig)
    meta = load_metadata(a.modes)
    reports = []
    ids = a.only or FS.MOVE_ORDER
    for mid in ids:
        p = os.path.join(feints, mid + ".mot")
        if not os.path.isfile(p):
            continue
        keys = _mot_to_fps_keys(p)
        cfg = clip_config(meta, mid)
        _fixed, rep = apply_root_fix(keys, rig, foot_mesh, cfg, clip_id=mid)
        reports.append(rep)
        print("%-6s %-24s xz=%-11s dY=%+.4f m ref=%+.4f m contactos=%2d gap[min/max]=%+.4f/%+.4f outliers=%d [%s]"
              % (rep["verdict"], mid, rep["xzMode"], rep["deltaYM"], rep["yRefNewM"],
                 len(rep["contactFrames"]), rep["contactMinGapM"] if rep["contactMinGapM"] is not None else 0.0,
                 rep["contactMaxGapM"] if rep["contactMaxGapM"] is not None else 0.0,
                 rep["outlierCount"], rep["referenceSource"]))
    if a.out and reports:
        write_reports(a.out, reports)
        print("reporte: %s/rootfix_report.{json,csv}" % a.out)
    return 1 if any(r["verdict"] == "REJECT" for r in reports) else 0


def cmd_legacy_root(a):
    """Motores nuevos (PES2021) con la posicion de raiz de los .mot antiguos."""
    body = FS.find_body(a.body)
    rig = FS.read_p6m_rig(body)
    foot_mesh = FS.read_foot_mesh(body, rig)
    meta = load_metadata(a.modes)
    os.makedirs(a.out, exist_ok=True)
    ids = a.only or FS.MOVE_ORDER
    rows = []
    full = {}
    for mid in ids:
        src_new = os.path.join(a.new, mid + ".mot")
        src_old = os.path.join(a.old, mid + ".mot")
        if not (os.path.isfile(src_new) and os.path.isfile(src_old)):
            continue
        new_dur, new_keys = read_mot_keys(src_new, legacy=False)
        old_dur, old_keys = read_mot_keys(src_old, legacy=False)
        fixed = replace_root_with_old(new_keys, old_keys)
        dst = os.path.join(a.out, mid + ".mot")
        patch_mot_root(src_new, dst, fixed)
        if a.copy_sidecars:
            for suf in (".root", ".ball", ".hit", ".foot"):
                side = src_new + suf
                if os.path.isfile(side):
                    shutil.copy2(side, dst + suf)
        # reporte de geometria con las rotaciones nuevas y la raiz antigua
        cfg = clip_config(meta, mid)
        lows = foot_lows(fixed, rig, foot_mesh)
        gaps_m = [model_to_m(y - float(foot_mesh["floor_y"])) for y in lows]
        band_u = m_to_model(cfg.get("contactBandM", 0.055))
        low_min = min(lows)
        contact_idx = [i for i, y in enumerate(lows) if y <= low_min + band_u] or [0]
        cg = [gaps_m[i] for i in contact_idx]
        thr = float(cfg.get("outlierThresholdM", 0.03))
        outliers = [{"frame": int(round(fixed[i][0])), "gapM": round(gaps_m[i], 5),
                     "kind": "float" if gaps_m[i] > 0 else "penetration"}
                    for i in contact_idx if abs(gaps_m[i]) > thr]
        xs = [k[1][0] for k in fixed]; ys = [k[1][1] for k in fixed]; zs = [k[1][2] for k in fixed]
        rep = {
            "id": mid, "mode": "legacy_root_position",
            "rootSource": "old.mot root position sampled by time (linear, clamped)",
            "newDuration": round(new_dur, 4), "oldDuration": round(old_dur, 4),
            "keys": len(fixed),
            "xFinalRange": [round(min(xs), 5), round(max(xs), 5)],
            "yFinalRange": [round(min(ys), 5), round(max(ys), 5)],
            "zFinalRange": [round(min(zs), 5), round(max(zs), 5)],
            "footGapMinM": round(min(gaps_m), 5),
            "footGapMedianM": round(sorted(gaps_m)[len(gaps_m) // 2], 5),
            "footGapMaxM": round(max(gaps_m), 5),
            "contactFrames": [int(round(fixed[i][0])) for i in contact_idx],
            "contactMinGapM": round(min(cg), 5),
            "contactMaxGapM": round(max(cg), 5),
            "outlierThresholdM": thr,
            "outliers": outliers,
            "outlierCount": len(outliers),
            "verdict": "WARN" if outliers else "OK",
        }
        rows.append(rep); full[mid] = rep
        print("%-6s %-24s raiz=%s..%s z=%+.1f pies[%+.3f/%+.3f/%+.3f] m outliers=%d" %
              (rep["verdict"], mid, min(xs), max(xs), zs[0],
               rep["footGapMinM"], rep["footGapMedianM"], rep["footGapMaxM"], len(outliers)))
    rep_dir = a.report or a.out
    os.makedirs(rep_dir, exist_ok=True)
    with open(os.path.join(rep_dir, "legacyroot_report.json"), "w", encoding="utf-8") as f:
        json.dump(full, f, ensure_ascii=False, indent=1)
    if rows:
        with open(os.path.join(rep_dir, "legacyroot_report.csv"), "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, fieldnames=["id", "verdict", "mode", "newDuration", "oldDuration",
                                               "keys", "footGapMinM", "footGapMedianM", "footGapMaxM",
                                               "contactMinGapM", "contactMaxGapM", "outlierCount"])
            w.writeheader()
            for r in rows:
                w.writerow({k: r.get(k) for k in w.fieldnames})
        print("reporte: %s/legacyroot_report.{json,csv}" % rep_dir)
    return 0


def cmd_apply(a):
    feints = a.feints or FS.default_feints()
    body = FS.find_body(a.body)
    rig = FS.read_p6m_rig(body)
    foot_mesh = FS.read_foot_mesh(body, rig)
    meta = load_metadata(a.modes)
    os.makedirs(a.out, exist_ok=True)
    reports = []
    ids = a.only or FS.MOVE_ORDER
    for mid in ids:
        src = os.path.join(feints, mid + ".mot")
        if not os.path.isfile(src):
            continue
        _mt, samples = read_mot_keys(src, legacy=a.legacy)
        if a.legacy:
            keys = [(i, rp, qs) for i, (_t, rp, qs) in enumerate(samples)]
        else:
            keys = _mot_to_fps_keys(src)
        cfg = clip_config(meta, mid)
        fixed, rep = apply_root_fix(keys, rig, foot_mesh, cfg, clip_id=mid)
        dst = os.path.join(a.out, mid + ".mot")
        patch_mot_root(src, dst, fixed)
        rep["legacyMot"] = bool(a.legacy)
        rep["keys"] = len(keys)
        rep["duration"] = round(samples[-1][0], 4)
        reports.append(rep)
        if a.copy_sidecars:
            for suf in (".root", ".ball", ".hit", ".foot"):
                side = src + suf
                if os.path.isfile(side):
                    shutil.copy2(side, dst + suf)
        print("%-6s %-24s xz=%-11s dY=%+.4f m ref=%+.4f m claves=%2d gap[min/max]=%+.4f/%+.4f outliers=%d [%s]"
              % (rep["verdict"], mid, rep["xzMode"], rep["deltaYM"], rep["yRefNewM"], len(keys),
                 rep["contactMinGapM"] if rep["contactMinGapM"] is not None else 0.0,
                 rep["contactMaxGapM"] if rep["contactMaxGapM"] is not None else 0.0,
                 rep["outlierCount"], rep["referenceSource"]))
    if reports:
        write_reports(a.out, reports)
        print("reporte: %s/rootfix_report.{json,csv}" % a.out)
    return 1 if any(r["verdict"] == "REJECT" for r in reports) else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("report", help="valida la pista raiz de .mot antes de exportar")
    r.add_argument("--feints", default=None, help="directorio de .mot (def: %s)" % FS.default_feints())
    r.add_argument("--body", default=None, help="cuerpo P6M con el rig y la malla de botas")
    r.add_argument("--modes", default=DEFAULT_MODES_PATH, help="metadatos por clip/ID")
    r.add_argument("--out", default=None, help="directorio para rootfix_report.{json,csv}")
    r.add_argument("--only", action="append", default=[], help="solo estos ids (repetible)")
    r.set_defaults(func=cmd_report)
    ap_ = sub.add_parser("apply", help="aplica la correccion raiz a .mot existentes (nuevos o legacy)")
    ap_.add_argument("--feints", required=True, help="directorio de .mot de entrada")
    ap_.add_argument("--out", required=True, help="directorio de salida de .mot corregidos")
    ap_.add_argument("--body", default=None, help="cuerpo P6M con el rig y la malla de botas")
    ap_.add_argument("--modes", default=DEFAULT_MODES_PATH, help="metadatos por clip/ID")
    ap_.add_argument("--legacy", action="store_true", help=".mot antiguos: reflexion Y en los 19 huesos, claves 15 Hz")
    ap_.add_argument("--copy-sidecars", action="store_true", help="copia .root/.ball/.hit/.foot junto al .mot")
    ap_.add_argument("--only", action="append", default=[], help="solo estos ids (repetible)")
    ap_.set_defaults(func=cmd_apply)
    lr = sub.add_parser("legacy-root", help=".mot nuevos con la posicion de raiz de los .mot antiguos")
    lr.add_argument("--new", required=True, help="directorio de .mot nuevos (30 Hz)")
    lr.add_argument("--old", required=True, help="directorio de .mot antiguos (raiz de referencia)")
    lr.add_argument("--out", required=True, help="directorio de salida")
    lr.add_argument("--body", default=None, help="cuerpo P6M con el rig y la malla de botas")
    lr.add_argument("--modes", default=DEFAULT_MODES_PATH, help="metadatos (banda/umbral del reporte)")
    lr.add_argument("--report", default=None, help="directorio del reporte legacyroot (def: --out)")
    lr.add_argument("--copy-sidecars", action="store_true", help="copia los sidecars nuevos junto al .mot")
    lr.add_argument("--only", action="append", default=[], help="solo estos ids (repetible)")
    lr.set_defaults(func=cmd_legacy_root)
    a = ap.parse_args()
    return a.func(a)


if __name__ == "__main__":
    sys.exit(main())
