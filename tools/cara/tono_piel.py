#!/usr/bin/env python3
"""Tono de piel PES 6 (0 blanca, 1 triguena, 2 morena, 3 negra) sobre la textura de piel.

La textura `face_bsm_alp` de una cara PES 2019/2020/2021 trae la piel, el pelo pintado,
cejas, ojos cerrados, labios y barba en el mismo atlas. Este modulo recolorea SOLO los
texeles de piel: conserva intactos el pelo, las cejas, los ojos, los labios, la barba y
los detalles finos (mismo RGB byte a byte donde la mascara es 0).

Metodo determinista (sin retoques manuales):
  - La mascara de piel es un peso continuo en HSV calculado sobre la propia textura:
    similitud de tono con la mediana de la piel (hue circular; excluye labios rojos),
    saturacion suficiente (excluye blanco/gris de ojos y brillos) y luminosidad por
    encima del umbral relativo a la piel (excluye pelo, cejas, barba y lineas oscuras).
  - La mediana ponderada RGB de los texeles de piel (peso > 0.5) se lleva al tono PES 6
    elegido con una ganancia por canal; las variaciones locales de luz/sombra y el
    detalle de la piel se conservan porque cada texel se multiplica por la misma
    ganancia. Los bordes de la mascara se mezclan de forma suave.

Tonos de referencia (mediana RGB de piel agrupada en k-means k=4 sobre las 1047 texturas
de cara 32x64 por defecto de 0_text.afs de PES 6 PSP, medidos con esta misma mascara):
  0 blanca   (192, 137, 120)
  1 triguena (179, 127, 101)
  2 morena   (131,  91,  66)
  3 negra    ( 83,  61,  47)

Uso directo:
  tono_piel.py ENTRADA.png SALIDA.png --tono {0,1,2,3} [--mascara MASCARA.png]

Tambien lo usan fmdl_cabeza.py y pes2021_a_p6m.py/pes2021_a_cara.py con --piel-tono.
"""
import argparse
import sys

import numpy as np
from PIL import Image

TONOS = {
    0: (192, 137, 120),
    1: (179, 127, 101),
    2: (131, 91, 66),
    3: (83, 61, 47),
}
NOMBRES = {0: "blanca", 1: "triguena", 2: "morena", 3: "negra"}


def _smooth(x, a, b):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


def _rgb2hsv(rgb):
    """RGB (0..255) float -> H (0..1), S (0..1), V (0..1)."""
    r, g, b = rgb[..., 0] / 255.0, rgb[..., 1] / 255.0, rgb[..., 2] / 255.0
    mx = np.maximum(np.maximum(r, g), b)
    mn = np.minimum(np.minimum(r, g), b)
    df = mx - mn
    h = np.zeros_like(mx)
    m = df > 1e-6
    rm = m & (mx == r)
    gm = m & (mx == g) & ~rm
    bm = m & (mx == b) & ~rm & ~gm
    h[rm] = ((g[rm] - b[rm]) / df[rm]) % 6.0
    h[gm] = (b[gm] - r[gm]) / df[gm] + 2.0
    h[bm] = (r[bm] - g[bm]) / df[bm] + 4.0
    h /= 6.0
    s = np.where(mx > 0.0, df / np.maximum(mx, 1e-6), 0.0)
    return h, s, mx


def mascara_piel(rgb):
    """Peso 0..1 por texel de que sea piel (1 piel, 0 pelo/ojos/labios/cejas/barba/fondo)."""
    h, s, v = _rgb2hsv(rgb)
    seed = (h > 0.025) & (h < 0.095) & (s > 0.15) & (s < 0.75) & (v > 0.28) & (v < 0.98)
    if int(seed.sum()) < 64:          # textura muy oscura/clara: semilla mas amplia
        seed = (h > 0.015) & (h < 0.11) & (s > 0.08) & (v > 0.18) & (v < 0.99)
    if int(seed.sum()) == 0:
        raise ValueError("no hay texeles de piel reconocibles en la textura")
    h0 = float(np.median(h[seed]))
    s0 = float(np.median(s[seed]))
    v0 = float(np.median(v[seed]))
    dh = np.abs(h - h0)
    dh = np.minimum(dh, 1.0 - dh)
    wh = 1.0 - _smooth(dh, 0.014, 0.032)       # tono calido de piel; corta labios rojos
    wl = _smooth(v, 0.30 * v0, 0.55 * v0)      # corta pelo/cejas/barba/lineas oscuras
    ws = _smooth(s, 0.25 * s0, 0.55 * s0)      # corta blanco/gris de ojos y brillos
    return wh * wl * ws


def _mediana_ponderada(xs, ws):
    o = np.argsort(xs)
    x = xs[o]
    w = ws[o]
    c = np.cumsum(w)
    return float(np.interp(c[-1] * 0.5, c, x))


def aplica_tono(im, tono):
    """Devuelve (imagen RGBA nueva, info) con la piel llevada al tono PES 6 `tono` (0..3)."""
    tono = int(tono)
    if tono not in TONOS:
        raise ValueError("tono de piel no valido %r (usa 0..3)" % (tono,))
    a = np.asarray(im.convert("RGBA"), np.float32).copy()
    rgb = a[..., :3]
    w = mascara_piel(rgb)
    sel = w > 0.5
    if int(sel.sum()) < 16:
        raise ValueError("la textura no tiene suficientes texeles de piel (peso > 0.5)")
    src = np.array([_mediana_ponderada(rgb[..., c][sel], w[sel]) for c in range(3)], np.float32)
    if (src <= 1e-3).any():
        raise ValueError("mediana de piel invalida: %s" % src.tolist())
    dst = np.asarray(TONOS[tono], np.float32)
    gain = dst / src
    out = np.clip(rgb * gain, 0.0, 255.0)
    a[..., :3] = rgb * (1.0 - w[..., None]) + out * w[..., None]
    rgb_out = np.clip(np.rint(a[..., :3]), 0, 255).astype(np.uint8)
    res = Image.fromarray(rgb_out, "RGB").convert("RGBA")
    res.putalpha(Image.fromarray(np.clip(np.rint(a[..., 3]), 0, 255).astype(np.uint8), "L"))
    info = {
        "tono": tono, "nombre": NOMBRES[tono],
        "mediana_origen": tuple(float(x) for x in src),
        "mediana_destino": tuple(int(x) for x in dst),
        "ganancia": tuple(float(x) for x in gain),
        "peso_medio": float(w.mean()),
        "texeles_piel": int(sel.sum()),
    }
    return res, info


def imprime_info(info):
    print("tono de piel PES6 %d (%s): mediana RGB (%.0f,%.0f,%.0f) -> (%d,%d,%d), "
          "ganancia x%.3f/x%.3f/x%.3f, %d texeles de piel (peso > 0.5)" % (
              info["tono"], info["nombre"],
              info["mediana_origen"][0], info["mediana_origen"][1], info["mediana_origen"][2],
              info["mediana_destino"][0], info["mediana_destino"][1], info["mediana_destino"][2],
              info["ganancia"][0], info["ganancia"][1], info["ganancia"][2], info["texeles_piel"]))


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("entrada", help="PNG de piel (face_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("salida", help="PNG RGBA de salida con el tono aplicado")
    ap.add_argument("--tono", type=int, required=True, choices=sorted(TONOS),
                    help="tono de piel PES 6: 0 blanca, 1 triguena, 2 morena, 3 negra")
    ap.add_argument("--mascara", help="PNG opcional de la mascara de piel (blanco=piel)")
    a = ap.parse_args()
    im = Image.open(a.entrada)
    res, info = aplica_tono(im, a.tono)
    res.save(a.salida)
    imprime_info(info)
    if a.mascara:
        rgb = np.asarray(im.convert("RGB"), np.float32)
        m = np.clip(np.rint(mascara_piel(rgb) * 255.0), 0, 255).astype(np.uint8)
        Image.fromarray(m, "L").save(a.mascara)
        print("mascara de piel -> %s" % a.mascara)
    print("%s -> %s (%dx%d)" % (a.entrada, a.salida, res.width, res.height))
    return 0


if __name__ == "__main__":
    sys.exit(main())
