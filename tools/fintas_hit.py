#!/usr/bin/env python3
"""Genera sidecars .hit (hit_data de PES 2021) para las fintas del port.

Lee docs/data/pes2021_fintas_balon.json (hueso, cuadro 30 Hz, desde_hueso cm,
root_fin cm) y escribe <clip>.mot.hit con columnas:
  frame_30 frame_60 bone_id ox_m oy_m oz_m root_fin_x_m root_fin_z_m
donde bone_id es 12 (sk_foot_r -> t1_12) o 13 (sk_foot_l -> t1_13) y los offsets
estan en metros en ejes locales del hueso (desde_hueso). El lector antiguo de
.mot.ball sigue siendo el respaldo si el .hit no existe.

Uso: fintas_hit.py --out DIR [--json JSON] [--validate]
"""
import argparse, json, os, sys

CLIPS = {
    "arcoiris": "feintrun_heellift_3_3_000",
    "arcoiris_parado": "feint_heellift_0_3_000",
    "arcoiris_flick": "feint_rainbowflick_0_3_000_y0_ver20",
    "arcoiris_atras": "feint_sombreroflick_meialua_0_3_180_y0_instep_ver23",
    "doble_toque": "feintrun_doubletouch_3_3_000_y0_in_in_ver21",
    "doble_toque_basico": "feint_doubletouch_0_3_000",
    "doble_toque_parado": "feint_doubletouch_0_3_000_y0_in_in_ver21",
    "doble_toque_salto": "feint_doubletouch_0_3_000_sole",
    "doble_toque_salto_trote": "feintrun_doubletouch_3_3_000_sole",
    "tunel_parado": "feint_nutmeg_0_4_000",
    "tunel_trote": "feintrun_nutmeg_3_4_000",
}
BONES = {"sk_foot_r": 12, "sk_foot_l": 13}

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--json", default="docs/data/pes2021_fintas_balon.json", help="tabla de hit_data")
    ap.add_argument("--out", required=True, help="directorio de los .mot (escribe <clip>.mot.hit)")
    ap.add_argument("--validate", action="store_true", help="comprueba huesos/cuadros/offsets finitos")
    a = ap.parse_args()
    data = json.load(open(a.json, encoding="utf-8"))
    n = 0
    for clip, raw in CLIPS.items():
        e = data.get(raw)
        if not e:
            print("SKIP %-24s sin %s en %s" % (clip, raw, a.json))
            continue
        lines = ["# frame_30 frame_60 bone_id ox_m oy_m oz_m root_fin_x_m root_fin_z_m"]
        for t in e.get("toques", []):
            bone = BONES.get(t.get("hueso"))
            if bone is None:
                raise SystemExit("%s: hueso desconocido %r" % (clip, t.get("hueso")))
            f30 = int(t["cuadro"]); f60 = f30 * 2
            off = [float(x) / 100.0 for x in t["desde_hueso"]]
            if a.validate:
                if f30 <= 0 or f60 != f30 * 2 or len(off) != 3 or any(abs(x) > 2.0 for x in off):
                    raise SystemExit("%s: toque invalido %r" % (clip, t))
            rf = [float(x) / 100.0 for x in e.get("root_fin", [0.0, 0.0])]
            lines.append("%d %d %d %.5f %.5f %.5f %.5f %.5f" % (f30, f60, bone, off[0], off[1], off[2], rf[0], rf[1]))
        p = os.path.join(a.out, clip + ".mot.hit")
        os.makedirs(a.out, exist_ok=True)
        open(p, "w", encoding="utf-8").write("\n".join(lines) + "\n")
        n += 1
        print("OK   %-24s %d toques -> %s" % (clip, len(e.get("toques", [])), p))
    print("sidecars: %d" % n)
    return 0
if __name__ == "__main__":
    sys.exit(main())
