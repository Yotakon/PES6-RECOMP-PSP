#!/usr/bin/env python3
"""Morphs de los 15 gestos de PES 6 a partir del rig/skinning del FMDL de PES 2021.

El juego envia 15 pesos de morph por cara (model_morph -> instancia+0x18) y el runtime
P6M ya los aplica si el modelo de cara trae canales MORPH llamados gesture_0..gesture_14
(runtime/common/ge.c, m->morph).  El FMDL de PES 2021 no trae morphs: trae huesos de
control facial y todos los vertices con pesos de skinning.  Este modulo convierte cada
gesto en traslaciones de esos huesos de control (LBS con los pesos del propio FMDL) y
fmdl_cabeza.py hornea los deltas por vertice resultantes en el P6M de la cara:

  - boca/mandibula: skf_jaw, skf_lip_*, skf_doublechin, skf_cheek_s_*, nasolabialfold_*
  - ojos/parpados: skf_eyelid_t/b_*, skf_orbicularisoculi_b_*, skf_cheek_*
  - cejas: skf_brow_i/o_*, skf_glabella

La direccion y amplitud de cada zona se toman de los 15 gestos originales de PES 6
(mismos indices que PSP/PS2/PC), medidos como desplazamiento medio por region sobre una
cara de referencia de PES 6 PC en las unidades originales del juego (x16 de PC = unidades
int16 de cara PES 6, las mismas en todas las caras; sin reescalar por altura).  La tabla
`gestos_pes6.json` (junto a este script) guarda esos vectores absolutos; `morph_rig.py
tabla` la regenera desde un .bin de cara de PES 6 PC.  No se transfiere geometria ni se
inventan formas: se aplican los pesos del rig del modelo a las amplitudes del gesto.

Uso:
  morph_rig.py ver [TABLA.json]
  morph_rig.py tabla CARA_PC.bin SALIDA.json
"""
import argparse
import json
import os
import struct
import sys
import zlib

import numpy as np

AQUI = os.path.dirname(os.path.abspath(__file__))
TABLA_DEF = os.path.join(AQUI, "gestos_pes6.json")

# Zona de la cara de referencia (PES 6, unidades int16 de cara) que define el movimiento
# de cada hueso de control del rig PES 2021.
BONE_REGION = {
    "skf_lip_t_c": "lip_t_c", "skf_lip_t_l": "lip_t_l", "skf_lip_t_r": "lip_t_r",
    "skf_lip_b_c": "lip_b_c", "skf_lip_b_l": "lip_b_l", "skf_lip_b_r": "lip_b_r",
    "skf_lip_volume": "lip_volume", "skf_lip_s_l": "lip_s_l", "skf_lip_s_r": "lip_s_r",
    "skf_jaw": "jaw", "skf_doublechin": "doublechin",
    "skf_nasolabialfold_t_l": "nasolabialfold_t_l",
    "skf_nasolabialfold_t_r": "nasolabialfold_t_r",
    "skf_cheek_s_l": "cheek_s_l", "skf_cheek_s_r": "cheek_s_r",
    "skf_cheek_l": "cheek_l", "skf_cheek_r": "cheek_r",
    "skf_brow_i_l": "brow_i_l", "skf_brow_i_r": "brow_i_r",
    "skf_brow_o_l": "brow_o_l", "skf_brow_o_r": "brow_o_r",
    "skf_glabella": "glabella",
    "skf_eyelid_t_l": "eyelid_t_l", "skf_eyelid_t_r": "eyelid_t_r",
    "skf_eyelid_b_l": "eyelid_b_l", "skf_eyelid_b_r": "eyelid_b_r",
    "skf_orbicularisoculi_b_l": "orbicularisoculi_b_l",
    "skf_orbicularisoculi_b_r": "orbicularisoculi_b_r",
    "skf_nose": "nose", "skf_nosewing_l": "nosewing_l", "skf_nosewing_r": "nosewing_r",
}


def mask_region(nm, P):
    """Vertices de la cara de referencia (skin, sin ojos ni dientes) de una zona."""
    x, y, z = P[:, 0], P[:, 1], P[:, 2]
    az = np.abs(z)
    if nm == "lip_t_c": return (az <= 40) & (y > -270) & (y < -130) & (x > 500)
    if nm == "lip_t_l": return (z > 40) & (z < 220) & (y > -270) & (y < -130) & (x > 500)
    if nm == "lip_t_r": return (z < -40) & (z > -220) & (y > -270) & (y < -130) & (x > 500)
    if nm == "lip_b_c": return (az <= 40) & (y >= -130) & (y < 20) & (x > 500)
    if nm == "lip_b_l": return (z > 40) & (z < 220) & (y >= -130) & (y < 20) & (x > 500)
    if nm == "lip_b_r": return (z < -40) & (z > -220) & (y >= -130) & (y < 20) & (x > 500)
    if nm == "lip_volume": return (az < 160) & (y > -270) & (y < 20) & (x > 600)
    if nm == "lip_s_l": return (z > 140) & (z < 300) & (y > -300) & (y < -10) & (x > 450)
    if nm == "lip_s_r": return (z < -140) & (z > -300) & (y > -300) & (y < -10) & (x > 450)
    if nm == "jaw": return (y >= -20) & (y < 190) & (az < 340) & (x > 300)
    if nm == "doublechin": return (y >= 70) & (y < 220) & (az < 280) & (x > 300)
    if nm == "nasolabialfold_t_l": return (z > 70) & (z < 300) & (y > -430) & (y < -230) & (x > 500)
    if nm == "nasolabialfold_t_r": return (z < -70) & (z > -300) & (y > -430) & (y < -230) & (x > 500)
    if nm == "cheek_s_l": return (z > 240) & (z < 470) & (y > -320) & (y < -30) & (x > 350)
    if nm == "cheek_s_r": return (z < -240) & (z > -470) & (y > -320) & (y < -30) & (x > 350)
    if nm == "cheek_l": return (z > 170) & (z < 470) & (y > -570) & (y < -330) & (x > 400)
    if nm == "cheek_r": return (z < -170) & (z > -470) & (y > -570) & (y < -330) & (x > 400)
    if nm == "brow_i_l": return (z > 30) & (z <= 230) & (y > -800) & (y < -625) & (x > 250)
    if nm == "brow_i_r": return (z < -30) & (z >= -230) & (y > -800) & (y < -625) & (x > 250)
    if nm == "brow_o_l": return (z > 230) & (z < 460) & (y > -800) & (y < -625) & (x > 250)
    if nm == "brow_o_r": return (z < -230) & (z > -460) & (y > -800) & (y < -625) & (x > 250)
    if nm == "glabella": return (az <= 30) & (y > -800) & (y < -625) & (x > 250)
    if nm == "eyelid_t_l": return (z >= 70) & (z < 440) & (y >= -640) & (y < -555) & (x > 500)
    if nm == "eyelid_t_r": return (z <= -70) & (z > -440) & (y >= -640) & (y < -555) & (x > 500)
    if nm == "eyelid_b_l": return (z >= 70) & (z < 440) & (y >= -555) & (y < -440) & (x > 500)
    if nm == "eyelid_b_r": return (z <= -70) & (z > -440) & (y >= -555) & (y < -440) & (x > 500)
    if nm == "orbicularisoculi_b_l": return (z >= 60) & (z < 330) & (y >= -565) & (y < -455) & (x > 550)
    if nm == "orbicularisoculi_b_r": return (z <= -60) & (z > -330) & (y >= -565) & (y < -455) & (x > 550)
    if nm == "nose": return (az < 60) & (y > -480) & (y < -250) & (x > 700)
    if nm == "nosewing_l": return (z >= 60) & (z < 180) & (y > -480) & (y < -280) & (x > 650)
    if nm == "nosewing_r": return (z <= -60) & (z > -180) & (y > -480) & (y < -280) & (x > 650)
    return np.zeros(len(P), bool)


def mide_tabla(ref_bin):
    """Mide los 15 gestos sobre una cara de referencia de PES 6 PC (.bin).

    Devuelve {region: [[dx,dy,dz] * 15]} con deltas en unidades int16 de cara PES 6
    (las originales del juego: dv del .bin PC x16; ejes x delante, y abajo, z lateral)."""
    import pc_face as PC  # mismo directorio
    d = open(ref_bin, "rb").read()
    z = zlib.decompress(d[32:32 + struct.unpack_from("<I", d, 4)[0]])
    n = struct.unpack_from("<I", z, 0)[0]
    offs = [struct.unpack_from("<I", z, 8 + 4 * k)[0] for k in range(n)] + [len(z)]
    m = z[offs[0]:offs[1]]
    vb, ib = struct.unpack_from("<II", m, 0x10)
    cnt, stride = struct.unpack_from("<HH", m, vb + 8)
    V = np.array([struct.unpack_from("<8f", m, vb + 16 + i * stride) for i in range(cnt)], float)
    P = V[:, :3] * 16.0
    tiras = PC.pc_strips(m, ib, cnt)
    sets = [set(sorted({v for tr in t for v in tr})) for t in tiras]
    # piel sin globos de ojo ni dientes (solo cabeza y parpados)
    skin = np.array(sorted((sets[2] | sets[3]) - sets[0] - sets[1]))
    Ps = P[skin]
    gestos = PC.pc_morphs(ref_bin)
    Dall = np.zeros((15, cnt, 3), float)
    for g, (iv, dv) in gestos.items():
        Dall[g, np.array(iv, int)] = np.array(dv, float) * 16.0
    tabla = {}
    for region in sorted(set(BONE_REGION.values())):
        mk = mask_region(region, Ps)
        if not mk.any() and region == "lip_b_c":
            mk = mask_region("lip_b_l", Ps) | mask_region("lip_b_r", Ps)
        if not mk.any():
            raise SystemExit("region sin vertices en %s: %s" % (ref_bin, region))
        filas = []
        for g in range(15):
            v = Dall[g, skin][mk].mean(0)
            filas.append([round(float(v[0]), 4), round(float(v[1]), 4), round(float(v[2]), 4)])
        tabla[region] = filas
    return tabla


def carga_tabla(path=None):
    with open(path or TABLA_DEF, "r", encoding="utf-8") as f:
        return json.load(f)


def translaciones(altura_cara=None, tabla=None):
    """{hueso: array (15,3)} en unidades int16 de cara PES 6 (las de la tabla)."""
    tabla = tabla if tabla is not None else carga_tabla()
    T = {}
    for bone, region in BONE_REGION.items():
        if region in tabla:
            T[bone] = np.array(tabla[region], np.float64)
    return T


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    v = sub.add_parser("ver", help="resumen de una tabla de gestos")
    v.add_argument("tabla", nargs="?", default=TABLA_DEF)
    t = sub.add_parser("tabla", help="mide y escribe la tabla desde una cara PES 6 PC .bin")
    t.add_argument("ref", help="cara de PES 6 PC (.bin de Kitserver)")
    t.add_argument("salida", help="JSON de salida")
    a = ap.parse_args()
    if a.cmd == "ver":
        tab = carga_tabla(a.tabla)
        print("%s: %d zonas, 15 gestos" % (a.tabla, len(tab)))
        for g in range(15):
            mx = max(max(abs(c) for c in tab[r][g]) for r in tab)
            reg = max(tab, key=lambda r: max(abs(c) for c in tab[r][g]))
            print("  gesture_%-2d max=%.2f u (%s)" % (g, mx, reg))
    else:
        tab = mide_tabla(a.ref)
        with open(a.salida, "w", encoding="utf-8") as f:
            json.dump(tab, f, sort_keys=True, indent=1)
            f.write("\n")
        print("%s: %d zonas, 15 gestos -> %s" % (a.ref, len(tab), a.salida))


if __name__ == "__main__":
    main()
