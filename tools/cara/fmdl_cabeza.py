#!/usr/bin/env python3
"""Cabeza completa de PES 2021 (cara + cuello + pelo) -> P6M, con union al cuello del cuerpo.
Importador por defecto PES 2021 -> P6M (para una carpeta de mod entera usar pes2021_a_p6m.py).
La salida estandar es un unico P6M FULL en assets/heads/<id>.p6m (p6m_a_runtime.py --pack);
las piezas de piel (cara y cuero cabelludo) se sueldan en una sola malla.

Se usan los datos de PES 2021 tal cual vienen en el mod, sin anadir ojos sinteticos ni
deformar la cara:
  - pieza 2 de face_high.fmdl: cara/cabeza (textura de piel, UVs originales)
  - pieza 0: cuello/pecho (179 v) + ovalo de la cuenca del ojo (58 v; es el que tapa el
    hueco del ojo con la propia textura de PES 2021). Por defecto se recorta la cabeza por
    la curva de Nico Paz (borde inferior de la cara de Nico, que coincide con el aro
    superior del cuello del cuerpo PS2) y se alinea el borde del corte al aro del cuerpo
    (`alinea_cuello_al_aro`): el cuello/pecho de PES 2021 queda fuera y se conserva el
    cuello del cuerpo PS2. El ovalo de la cuenca se conserva. `--corte-y Y` corta en
    horizontal; `--sin-corte` deja la pieza 0 completa (modo unificado antiguo, con la
    pieza de cuello/pecho del cuerpo PS2 sustituida y su parte bajo la camisa encogida).
  - mallas de face_high.fmdl clasificadas por el NOMBRE de su material (no por indices
    fijos, que cambian entre mods PES 2019/2020/2021): piel (fox_skin_mat; la malla de mas
    triangulos es la cabeza y la otra el cuello/pieza 0), eyeline_SG (todas sus mallas),
    fox_eyelash_mat (pestañas) y fox_eyeOcclusion_mat (oclusion, opcional). Materiales
    auxiliares como collar_ao se omiten sin confundirlos con piezas de la cara.
  - hair_high.fmdl, tambien por material: fox_hair_mat -> pelo con el atlas y alpha-test
    GEQUAL 64; fox_head_shell_mat -> casquete interior de pelo; fox_skin_mat -> cuero
    cabelludo como pieza de piel con face_bsm_alp (rigido con la cabeza, sin alpha-test de
    pelo); fox_goggle_frame_mat (anillo/choker del cuello) y desconocidos se omiten.
    Se descartan tambien los triangulos de area nula de plantilla (tarjetas muertas).
    --ojos-fmdl eye_new.fmdl --ojos-png eye_sclera.png --face-diff face_diff.bin anade los
    globos oculares comunes colocados con los datos de face_diff.bin (escala eyes_size y
    offsets eyeL/eyeR; mismas UVs, sin deformar; si face_diff los entierra no se anaden).
    --ojos-color color.png (eye_color_sub_XX de dt00) colorea el iris sobre eye_sclera
    (p. ej. eye_color_sub_00_darkbrown: negro/marron muy oscuro; 01_brown: marron).
    --oral oral.fmdl --oral-png oral_bsm.png anade los dientes/boca interior con su textura
    y sus pesos (dientes superiores sk_head, inferiores skf_jaw); sus vertices reciben
    tambien los 15 gestos para que se muevan con la mandibula.
    Piezas del ojo: eyeline 1/3 (geometria original), pestañas 5 con face_eyelash_alp.ftex de
    dt00 (--pestanas-png) y oclusion 6 con eye_occlusion_alp.ftex (--oclusion); usan sus
    texturas tal cual (sin atlas procedural, sin desplazar pestañas ni escalar alfa) y sus
    pesos del rig reciben los gestos de parpados.
    Con el rig del FMDL (huesos de control facial + pesos de todos los vertices) se hornean
    los 15 gestos del juego (gesture_0..14, MORPH del P6M) como traslaciones de los huesos
    de boca/parpados/cejas con la amplitud de los gestos originales de PES 6 (morph_rig.py,
    gestos_pes6.json); el juego los aplica con sus pesos (model_morph). --sin-morphs lo apaga.
Las texturas se embeben tal cual (piel hasta 1024 para el detalle fino del ojo pintado,
pelo hasta 1024 para que el recorte alfa de los mechones sea preciso); no hay ojos
inventados. Con --piel-tono 0..3 (0 blanca, 1 triguena, 2 morena, 3 negra) la piel de
face_bsm_alp se recolorea al tono PES 6 elegido con tono_piel.py, conservando intactos
labios, pelo, ojos, cejas, barba y detalles finos (por defecto la textura no se toca).

Espacio del cuerpo PS2: el cuerpo mira hacia -Z y su +X es la izquierda del jugador.
La cara 2021 (FMDL transformada: x delante, y arriba, z lateral) pasa al espacio de la
cara PSP/PES 6 (x delante, y abajo con menton +222 y coronilla -1320 -> escala Y
1542/(coronilla-menton)) y de ahi al cuerpo con la misma correspondencia que la cara de
Nico Paz PC sobre el hueso de la cabeza t1_16:
  y_cuerpo = (y - menton)*(1542/(coronilla-menton))/16 + (bind_y(t1_16) - 222/16) - down
  x_cuerpo =  (z/16)*sxz + ox
  z_cuerpo = -(x/16)*sxz + oz    (sxz=0.94 por defecto: grosor del cuello = aro de Nico)
Por defecto la piel es la pieza 2 (cara) + pieza 0 recortada por la curva de Nico (deja el
ovalo de la cuenca); el cuero cabelludo de hair_high.fmdl no se importa. La cara va atras
(oz=5.0) y el borde del corte se alinea uniformemente con el aro del cuello del cuerpo PS2
(`alinea_cuello_al_aro`, sin que sobresalga la pieza frontal); --down 16 por defecto.
`--corte-nico` se acepta por compatibilidad (ya es el defecto); `--sin-corte` deja la
pieza 0 completa (modo unificado antiguo); `--corte-y Y` corta en horizontal;
`--sin-ajuste-cuello` desactiva la alineacion uniforme al aro (legado). El pelo no se
recorta salvo --corte-pelo.

  fmdl_cabeza.py FACE_HIGH.fmdl HAIR_HIGH.fmdl SALIDA.p6m \\
      --piel cara.png --pelo-png pelo.png \\
      [--cuerpo CUERPO.p6m] [--corte-nico | --corte-y Y] [--corte-pelo] \\
      [--down 8|12|16] [--pelo-atest 64] [--offset x,y,z]  (down 16 por defecto)

  fmdl_cabeza.py ... --cuerpo tmp/shirt_tucked.p6m   # fusiona con cuerpo (SKEL/ANIM)
      y pondera la cabeza y el pelo al hueso t1_16 (128); anade materiales/texturas.

Texturas desde el .ftex del mod (ver tools/cara/ftex_png.py):
  ftex_png.py face_bsm_alp.ftex cara.png
  ftex_png.py hair_parts_bsm_alp.ftex pelo.png
"""
import argparse
import hashlib
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fmdl_face as F  # noqa: E402
import morph_rig as MR  # noqa: E402
import face_diff as FD  # noqa: E402
import tono_piel as TP  # noqa: E402
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "p6m")))
import p6m_lib as P6M  # noqa: E402

# Corte de la cara de Nico Paz PC: bucle inferior de 10 vertices (coincide con el aro del
# cuello del cuerpo) pasado al espacio del cuerpo con el ajuste canonico, en pares (z, y).
# Delante de z=-9,68 continua la pendiente del primer tramo hasta la barbilla (-25,72 ->
# 656,91) y mas alla; detras queda plano a 673,776.
CORTE_Z = (-9.679, 4.240, 20.721, 29.521)
CORTE_Y = (664.976, 671.857, 673.776, 673.776)

# Ajuste horizontal por defecto del mod de Valderrama para el corte al cuello: centra en x
# el borde del cuello y reduce la escala horizontal a 0.94 para que el grosor del cuello
# quede igual que el aro de Nico Paz (x +-25,76). La cara va atras (OZ_DEF=5.0) para que la
# pieza frontal del cuello no sobresalga del cuello del cuerpo y el aro se alinee de forma
# uniforme con alinea_cuello_al_aro.
OX_DEF = 1.0
OZ_DEF = 5.0
SXZ_DEF = 0.94
# Bajada de la cara para acortar el cuello visible (menton-cuello). Por defecto 16
# (el usuario pidio recortar el cuello hasta 16; 8/12 quedan disponibles con --down).
DOWN_DEF = 16.0
# Giro rigido de cabeceo por defecto para que la cara 2021 mire al frente en reposo. Medido
# contra la cara canonica PES 6 PC del mismo jugador (Falcao 2012): la malla 2021 viene
# ~7,9 grados hacia abajo; se levanta alrededor del pivote del hueso de la cabeza (las
# animaciones del juego la giran despues normalmente). No deforma nada.
PITCH_DEF = 8.0
# Aro superior del cuello del cuerpo PS2/PES 6 (bucle de 10 vertices de Nico Paz, en el
# espacio del cuerpo): borde de la abertura donde encaja la cabeza. El corte de la piel
# de la cara se alinea con este aro para cerrar el cuello por todo el frente.
ARO_NICO = np.array([
    [-7.2, 656.913, -25.716], [7.2, 656.913, -25.716],
    [20.0, 664.976, -9.679], [25.762, 671.857, 4.24],
    [19.569, 673.776, 20.721], [9.531, 673.776, 29.521],
    [-9.531, 673.776, 29.521], [-19.569, 673.776, 20.721],
    [-25.762, 671.857, 4.24], [-20.0, 664.976, -9.679],
], float)
# Altura (unidades del cuerpo) sobre el corte en la que el ajuste al aro deja de actuar.
CUELLO_MEZCLA = 12.0
# t1_16 en reposo del cuerpo 0996 (si se genera sin --cuerpo).
BX_DEF, BY_DEF, BZ_DEF = -0.002, 670.576, 0.721

# Presets exactos de dientes para caras oficiales cuyo FMDL trae la boca abierta de
# reposo (la tarjeta de Ronaldinho muestra los dientes superiores hasta el labio y los
# inferiores tapados). Se reconocen por SHA-256 del face_high.fmdl y del oral.fmdl del
# CPK oficial, no por nombre de carpeta ni por heuristica de geometria.
PRESETS_DIENTES = {
    ("1bcd81e60c6710156ebedc0095b6d5135b9f4c9a76e903aa614b310402933818",
     "6998e89444fde7b7585b038972313088ee5d2386742c41ff2efc0a1fc2940eb5"):
        ("Ronaldinho G. 134845 (PES 2020 DP5 / PES 2021 DP2)", 30.0, 10.0),
    ("5dc3d1b1138202fa4f6eb282334a15601c58fafd6af639214c3a426afb684d30",
     "fcbec3fcb3ae96a74a6a4a3ec52ee162190a637396a80d478ccc863f29a3a4b7"):
        ("Ronaldinho 141591 (PES 2021 DP4)", 30.0, 10.0),
}


def sha256_archivo(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for bloque in iter(lambda: f.read(1 << 20), b""):
            h.update(bloque)
    return h.hexdigest()


def preset_dientes(cara, oral):
    """Preset (nombre, bajar_superiores, bajar_inferiores) o None para esta cara oficial."""
    try:
        return PRESETS_DIENTES.get((sha256_archivo(cara), sha256_archivo(oral)))
    except OSError:
        return None


def y_corte_nico(z):
    """Altura del corte de Nico Paz (aro del cuello) para cada z del cuerpo."""
    z = np.asarray(z, float)
    pend0 = (CORTE_Y[1] - CORTE_Y[0]) / (CORTE_Z[1] - CORTE_Z[0])
    y = np.interp(z, CORTE_Z, CORTE_Y)
    y = np.where(z < CORTE_Z[0], CORTE_Y[0] + pend0 * (z - CORTE_Z[0]), y)
    return y


# Limites del ajuste automatico global del cuello (uniformes para cualquier cara):
# mantiene la cara en el sitio canonico y solo corrige lo justo para que el contorno
# natural del corte coincida con el aro del cuerpo antes de la mezcla local.
AUTO_DOWN_LIM = (15.0, 17.0)
AUTO_SXZ_LIM = (0.90, 0.98)
AUTO_OX_LIM = (0.6, 1.4)
AUTO_OZ_LIM = (3.5, 6.5)
# Labio interno de cuello (invisible): cubre cualquier grieta subpixel entre el borde de
# la piel y el aro del cuerpo; queda dentro del cuello PS2, sin cambiar la silueta.
_TABLA_ARO = None


def tabla_aro(nb=720):
    """LUT circular (r, y) del aro del cuello del cuerpo en funcion del angulo."""
    global _TABLA_ARO
    if _TABLA_ARO is not None and _TABLA_ARO[0] == nb:
        return _TABLA_ARO[1:]
    cx = float(ARO_NICO[:, 0].mean())
    cz = float(0.5 * (ARO_NICO[:, 2].min() + ARO_NICO[:, 2].max()))
    th = -np.pi + (np.arange(nb) + 0.5) * 2.0 * np.pi / nb
    rt = np.full(nb, np.nan)
    yt = np.full(nb, np.nan)
    for i, t in enumerate(th):
        d = np.array([np.sin(t), np.cos(t)])
        best = None
        for k in range(len(ARO_NICO)):
            p1 = ARO_NICO[k]
            p2 = ARO_NICO[(k + 1) % len(ARO_NICO)]
            a = np.array([p1[0] - cx, p1[2] - cz])
            ex = np.array([p2[0] - p1[0], p2[2] - p1[2]])
            den = d[0] * ex[1] - d[1] * ex[0]
            if abs(den) < 1e-12:
                continue
            tt = (a[0] * ex[1] - a[1] * ex[0]) / den
            ss = (a[0] * d[1] - a[1] * d[0]) / den
            if tt > 0.0 and -1e-6 <= ss <= 1.0 + 1e-6:
                yy = p1[1] + ss * (p2[1] - p1[1])
                if best is None or tt < best[0]:
                    best = (tt, yy)
        if best is not None:
            rt[i], yt[i] = best
    _TABLA_ARO = (nb, cx, cz, th, rt, yt)
    return cx, cz, th, rt, yt


def _error_contorno_aro(Q0, I, pitch, down, sxz, ox, oz, piv, tabla):
    """RMS/max de la distancia entre el contorno del corte y el aro del cuerpo (sin deformar)."""
    cx, cz, _th, rt_lut, yt_lut = tabla
    Q = np.array(Q0, float, copy=True)
    Q[:, 0] = Q0[:, 0] * sxz + ox
    Q[:, 1] = Q0[:, 1] - down
    Q[:, 2] = Q0[:, 2] * sxz + oz
    if abs(pitch) > 1e-9:
        cp, sp = float(np.cos(np.radians(pitch))), float(np.sin(np.radians(pitch)))
        R = Q - piv
        Q = np.array(Q, float, copy=True)
        Q[:, 1] = R[:, 1] * cp - R[:, 2] * sp + piv[1]
        Q[:, 2] = R[:, 1] * sp + R[:, 2] * cp + piv[2]
    T = Q[I]
    f = T[:, :, 1] - y_corte_nico(T[:, :, 2])
    pts = []
    for a, b in ((0, 1), (1, 2), (2, 0)):
        fa, fb = f[:, a], f[:, b]
        mask = fa * fb < 0.0
        if not mask.any():
            continue
        t = (fa[mask] / (fa[mask] - fb[mask]))[:, None]
        pts.append(T[mask, a] * (1.0 - t) + T[mask, b] * t)
    if not pts:
        return 999.0, 999.0, 0
    bp = np.vstack(pts)
    th = np.arctan2(bp[:, 0] - cx, bp[:, 2] - cz)
    r = np.hypot(bp[:, 0] - cx, bp[:, 2] - cz)
    nb = len(rt_lut)
    u = ((th + np.pi) / (2.0 * np.pi) * nb - 0.5) % nb
    i0 = np.floor(u).astype(int) % nb
    i1 = (i0 + 1) % nb
    fr = u - np.floor(u)
    rt = rt_lut[i0] * (1.0 - fr) + rt_lut[i1] * fr
    yt = yt_lut[i0] * (1.0 - fr) + yt_lut[i1] * fr
    d = np.hypot(rt - r, yt - bp[:, 1])
    if not np.isfinite(d).all():
        return 999.0, 999.0, 0
    return float(np.sqrt((d ** 2).mean())), float(d.max()), int(len(d))


def auto_ajuste_cuello(piezas_piel, chin, sy, bx, by, bz, pitch, down0, sxz0, ox0, oz0):
    """Ajuste global automatico (down, sxz, ox, oz) para cualquier cara.

    piezas_piel: lista de (P_face, I) de TODAS las piezas de piel (cara y cuero cabelludo);
    se evalua el contorno de corte completo (360 grados) contra el aro del cuerpo. Busca en
    un entorno acotado de los valores canonicos la transformacion uniforme que minimiza el
    peor error y la media; asi la deformacion residual es minima y uniforme. El pitch no se
    toca (es orientacion). Devuelve (down, sxz, ox, oz, rms_antes, max_antes, rms_despues,
    max_despues)."""
    Qs, Is, off = [], [], 0
    for P2, Ib in piezas_piel:
        Ib = np.asarray(Ib, np.int64).reshape(-1, 3)
        if len(Ib) == 0:
            continue
        Qs.append(np.c_[(P2[:, 2] / 16.0), P2[:, 1] * sy - chin * sy + by - 222.0 / 16.0,
                        -P2[:, 0] / 16.0])
        Is.append(Ib + off)
        off += len(P2)
    Q0 = np.vstack(Qs)
    I = np.vstack(Is)
    piv = np.array([bx, by, bz], float)
    tabla = tabla_aro()
    lo = np.array([max(AUTO_DOWN_LIM[0], down0 - 1.0), max(AUTO_SXZ_LIM[0], sxz0 - 0.04),
                   max(AUTO_OX_LIM[0], ox0 - 0.4), max(AUTO_OZ_LIM[0], oz0 - 1.5)], float)
    hi = np.array([min(AUTO_DOWN_LIM[1], down0 + 1.0), min(AUTO_SXZ_LIM[1], sxz0 + 0.04),
                   min(AUTO_OX_LIM[1], ox0 + 0.4), min(AUTO_OZ_LIM[1], oz0 + 1.5)], float)
    def err(q):
        return _error_contorno_aro(Q0, I, pitch, float(q[0]), float(q[1]), float(q[2]),
                                   float(q[3]), piv, tabla)
    e0 = err(np.array([down0, sxz0, ox0, oz0], float))
    best_q = np.array([down0, sxz0, ox0, oz0], float)
    best_e = e0
    rng = np.random.default_rng(20261219)
    for i in range(1200):
        if i < 350:
            q = lo + rng.random(4) * (hi - lo)
        else:
            escala = 0.45 if i < 800 else 0.18
            q = np.clip(best_q + rng.normal(0.0, escala * (hi - lo) * 0.5), lo, hi)
        e = err(q)
        # minimax suave: baja el peor error del contorno sin sacrificar la media
        if (e[1] + 0.5 * e[0]) < (best_e[1] + 0.5 * best_e[0]) - 1e-9:
            best_q, best_e = q, e
    return (float(best_q[0]), float(best_q[1]), float(best_q[2]), float(best_q[3]),
            e0[0], e0[1], best_e[0], best_e[1])


def ajusta_pecho_bajo_camisa(Q, y0=652.0, alto=90.0, encoge=0.16):
    """Encoge suavemente la parte del pecho de la pieza 0 que queda debajo de la camiseta.

    Solo afecta a y < y0 (cuello/nape visible no se toca): por debajo del cuello la piel
    de PES 2021 se mete un poco hacia el eje del cuerpo para que quede dentro de la
    camisa/cuello del cuerpo PS2 sin rozar ni asomar, manteniendo la forma del cuello y
    la nuca. El peso crece suave desde y0 hasta y0-alto."""
    Q = np.asarray(Q, float).copy()
    t = np.clip((y0 - Q[:, 1]) / max(1e-6, alto), 0.0, 1.0)
    w = t * t * (3.0 - 2.0 * t) * encoge
    cx, cz = 0.0, 2.0
    Q[:, 0] = cx + (Q[:, 0] - cx) * (1.0 - w)
    Q[:, 2] = cz + (Q[:, 2] - cz) * (1.0 - w)
    return Q


def compacta(P, U, I, W=None, N=None):
    """Quita vertices sin usar y reindexa (opcionalmente pesos W y normales N)."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    e = np.sort(I.ravel())
    uq, first = np.unique(e, return_index=True)
    orden = np.argsort(first)
    usados = uq[orden]
    remap = np.full(len(P), -1, np.int64)
    remap[usados] = np.arange(len(usados))
    P2, U2, I2 = P[usados], U[usados], remap[I].astype(np.uint32)
    out = [P2, U2, I2]
    if W is not None:
        out.append(np.asarray(W, float)[usados])
    if N is not None:
        out.append(np.asarray(N, float)[usados])
    return tuple(out)


def invierte(I):
    return np.asarray(I, np.uint32).reshape(-1, 3)[:, [0, 2, 1]]


def normales(P, I):
    N = np.zeros_like(P)
    fn = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
    for k in range(3):
        np.add.at(N, I[:, k], fn)
    ln = np.linalg.norm(N, axis=1)
    ln[ln == 0] = 1.0
    return N / ln[:, None]


def normales_autoras_a_cuerpo(Nraw, sxz, sy, cp, sp, pitch):
    """Normales autoradas del FMDL (crudas, x lateral/y arriba/z delante) al espacio del
    cuerpo con la misma transformacion exacta que los vertices: giro de ejes, inversa
    traspuesta de la escala no uniforme, normalizacion y giro rigido de cabeceo."""
    N = np.asarray(Nraw, float)
    Nt = N      # transforma() y a_cuerpo() intercambian X/Z dos veces: mismos ejes crudos
    # vertices: x = raw_x/16*sxz, y = raw_y*sy, z = -raw_z/16*sxz -> L = diag(sxz/16, sy, -sxz/16)
    Nb = np.column_stack([Nt[:, 0] / (sxz / 16.0), Nt[:, 1] / sy, Nt[:, 2] / (-sxz / 16.0)])
    ln = np.linalg.norm(Nb, axis=1)
    if not np.isfinite(ln).all() or (ln <= 0).any():
        raise SystemExit("normal autorada nula o no finita en el FMDL")
    Nb = Nb / ln[:, None]
    if abs(pitch) > 1e-9:
        out = Nb.copy()
        out[:, 1] = Nb[:, 1] * cp - Nb[:, 2] * sp
        out[:, 2] = Nb[:, 1] * sp + Nb[:, 2] * cp
        Nb = out
        Nb = Nb / np.linalg.norm(Nb, axis=1)[:, None]
    return Nb


def es_outward(P, I, centro):
    tri = P[I]
    fn = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
    c = tri.mean(1)
    return float((fn * (c - centro)).sum()) >= 0.0


def recorta(P, U, I, corte=None, yc=None, ruta='', W=None, N=None):
    """Recorta por la superficie y >= yc (si yc) o por la curva de corte (si corte).
    Interpola posicion, UV, pesos W y normales N con el mismo factor al de la arista.
    Devuelve los arrays presentes en el mismo orden (P,U,I[,W][,N],quitados)."""
    P = np.asarray(P, float)
    U = np.asarray(U, float)
    I = np.asarray(I, np.uint32).reshape(-1, 3)
    if corte is None and yc is None:
        out = [P, U, I]
        if W is not None: out.append(W)
        if N is not None: out.append(N)
        out.append(0)
        return tuple(out)
    s = (P[:, 1] - yc) if yc is not None else corte(P)
    V = [tuple(p) for p in P]
    VU = [tuple(u) for u in U]
    VW = [tuple(w) for w in W] if W is not None else None
    VN = [tuple(n) for n in N] if N is not None else None
    out = []
    quitados = 0
    for t in I:
        dentro = s[t] >= 0.0
        n = int(dentro.sum())
        if n == 0:
            quitados += 1
            continue
        if n == 3:
            out.append(tuple(int(x) for x in t))
            continue
        poly = []
        for k in range(3):
            i, j = int(t[k]), int(t[(k + 1) % 3])
            if dentro[k]:
                poly.append(i)
            if dentro[k] != dentro[(k + 1) % 3]:
                al = s[i] / (s[i] - s[j])
                V.append(tuple(P[i] + (P[j] - P[i]) * al))
                VU.append(tuple(U[i] + (U[j] - U[i]) * al))
                if W is not None:
                    VW.append(tuple(W[i] + (W[j] - W[i]) * al))
                if N is not None:
                    VN.append(tuple(N[i] + (N[j] - N[i]) * al))
                poly.append(len(V) - 1)
        for k in range(1, len(poly) - 1):
            a, b, c = poly[0], poly[k], poly[k + 1]
            if a == b or b == c or a == c:
                continue
            out.append((a, b, c))
    if not out:
        res = [np.zeros((0, 3)), np.zeros((0, 2)), np.zeros((0, 3), np.uint32)]
        if W is not None: res.append(np.zeros((0, np.asarray(W).shape[1])))
        if N is not None: res.append(np.zeros((0, 3)))
        res.append(quitados)
        return tuple(res)
    P2 = np.array(V, float)
    U2 = np.array(VU, float)
    I2 = np.array(out, np.uint32)
    W2 = np.array(VW, float) if W is not None else None
    N2 = np.array(VN, float) if N is not None else None
    return compacta(P2, U2, I2, W=W2, N=N2) + (quitados,)



def alinea_cuello_al_aro(todas, mezcla=CUELLO_MEZCLA, movidos=None):
    """Alinea el borde del corte de la piel con el aro del cuello del cuerpo (ARO_NICO).

    El recorte deja la piel de la cara/pieza 0/cuero cabelludo sobre la curva y_corte(z);
    esa curva no coincide con el aro real del cuello (sobre todo en el frente, donde el aro
    del cuerpo es mas ancho/plano y el cuello de PES 2021 mas redondeado): queda un escalon
    y una rendija entre el cuello de la cara y el del cuerpo. Aqui se deforma solo la parte
    baja del cuello: se proyecta cada vertice de la piel en coordenadas cilindricas
    (theta, radio, y) alrededor del eje del cuello y se lleva radial y verticalmente hacia
    el aro del cuerpo, con peso 1 en el borde del corte (s=0) que se desvanece suavemente
    hasta 0 a `mezcla` unidades por encima (s = y - y_corte(z)). El borde del corte queda
    exactamente sobre el aro (mismo x, y, z) en todo el frente y lados; la cara no se toca.
    Devuelve estadisticas (n_vertices, desplazamiento maximo)."""
    cyc = lambda z: y_corte_nico(z)
    # eje del cuello: centro del aro en x-z
    cx = float(ARO_NICO[:, 0].mean())
    cz = float(0.5 * (ARO_NICO[:, 2].min() + ARO_NICO[:, 2].max()))
    # funcion radio/altura del aro para cada angulo (poligono cerrado en x-z)
    def haz(seg, theta):
        d = np.array([np.sin(theta), np.cos(theta)])
        best = None
        for p1, p2 in seg:
            e = np.array([p2[0] - p1[0], p2[2] - p1[2]]) if p1.shape[0] == 3 else None
            # seg guarda puntos 3D (x,y,z)
            a = np.array([p1[0] - cx, p1[2] - cz])
            ex = np.array([p2[0] - p1[0], p2[2] - p1[2]])
            den = d[0] * ex[1] - d[1] * ex[0]
            if abs(den) < 1e-12:
                continue
            tt = (a[0] * ex[1] - a[1] * ex[0]) / den
            ss = (a[0] * d[1] - a[1] * d[0]) / den
            if tt > 0.0 and -1e-6 <= ss <= 1.0 + 1e-6:
                yy = p1[1] + ss * (p2[1] - p1[1])
                if best is None or tt < best[0]:
                    best = (tt, yy)
        return best
    aro_seg = [(ARO_NICO[i], ARO_NICO[(i + 1) % len(ARO_NICO)]) for i in range(len(ARO_NICO))]
    # segmentos del borde del corte de la piel (aristas de contorno sobre la curva de corte)
    corte_seg = []
    for nombre, Q, U, J, tipo in todas:
        if tipo != "piel":
            continue
        e = np.sort(np.concatenate([J[:, [0, 1]], J[:, [1, 2]], J[:, [2, 0]]]), axis=1)
        uq, cnt = np.unique(e, axis=0, return_counts=True)
        bd = uq[cnt == 1]
        f = Q[:, 1] - cyc(Q[:, 2])
        # los vertices de interseccion de recorta pueden quedar a ~0.25 u de la curva
        # (la curva es lineal a trozos en z, la arista no); incluir todo el borde del corte
        on = np.abs(f) < 0.45
        for a, b in bd:
            if on[a] and on[b]:
                corte_seg.append((Q[a], Q[b]))
    if not corte_seg:
        print("ajuste del cuello: sin borde de corte en la piel, no se ajusta")
        return 0, 0.0
    # LUT circular de radio/altura actuales del corte y del aro
    NB = 1440
    tabla = np.zeros((NB, 2))          # [r_actual, y_actual]
    tabla_t = np.zeros((NB, 2))        # [r_aro, y_aro]
    valid = np.zeros(NB, bool)
    for i in range(NB):
        th = -np.pi + (i + 0.5) * 2.0 * np.pi / NB
        h = haz(aro_seg, th)
        tabla_t[i] = (h[0], h[1]) if h else (np.nan, np.nan)
        hits = []
        for p1, p2 in corte_seg:
            d = np.array([np.sin(th), np.cos(th)])
            a = np.array([p1[0] - cx, p1[2] - cz])
            ex = np.array([p2[0] - p1[0], p2[2] - p1[2]])
            den = d[0] * ex[1] - d[1] * ex[0]
            if abs(den) < 1e-12:
                continue
            tt = (a[0] * ex[1] - a[1] * ex[0]) / den
            ss = (a[0] * d[1] - a[1] * d[0]) / den
            if tt > 0.0 and -1e-6 <= ss <= 1.0 + 1e-6:
                hits.append((tt, p1[1] + ss * (p2[1] - p1[1])))
        if hits:
            hs = np.array(hits)
            # si dos piezas se solapan en el angulo, promedio (quedan a <1 u)
            tabla[i] = (hs[:, 0].mean(), hs[:, 1].mean())
            valid[i] = True
    # rellenar angulos sin segmento (huecos entre piezas) por interpolacion circular
    idx = np.arange(NB)
    if valid.any():
        vi = idx[valid]
        for col in range(2):
            tabla[:, col] = np.interp(idx, np.append(vi, vi[0] + NB),
                                      np.append(tabla[vi, col], tabla[vi[0], col]))
    else:
        print("ajuste del cuello: no se pudo leer el borde del corte, no se ajusta")
        return 0, 0.0
    if np.isnan(tabla_t[:, 0]).any():
        print("ajuste del cuello: el aro no cubre todo el angulo, no se ajusta")
        return 0, 0.0
    dr_tab = tabla_t[:, 0] - tabla[:, 0]
    dy_tab = tabla_t[:, 1] - tabla[:, 1]
    # vertices del contorno del corte (borde real de la malla en la zona baja de la piel):
    # se fijan exactamente al poligono del aro; el resto de la piel se mezcla suavemente.
    bordes = {}
    for p in todas:
        if p[4] != "piel":
            continue
        Q = np.asarray(p[1], float)
        J = np.asarray(p[3], np.uint32).reshape(-1, 3)
        mask = np.zeros(len(Q), bool)
        if len(Q) and len(J):
            e = np.sort(np.concatenate([J[:, [0, 1]], J[:, [1, 2]], J[:, [2, 0]]]), axis=1)
            uq, cnt = np.unique(e, axis=0, return_counts=True)
            bvs = np.unique(uq[cnt == 1].ravel())
            mask[bvs] = True
            mask &= (Q[:, 1] - cyc(Q[:, 2])) <= 0.5
        bordes[id(p)] = mask
    nb_mod = 0
    dmax = 0.0
    for p in todas:
        if p[4] != "piel":
            continue
        Q = np.asarray(p[1], float)
        if len(Q) == 0:
            continue
        s = Q[:, 1] - cyc(Q[:, 2])
        th = np.arctan2(Q[:, 0] - cx, Q[:, 2] - cz)
        u = ((th + np.pi) / (2.0 * np.pi) * NB - 0.5) % NB
        i0 = np.floor(u).astype(int) % NB
        i1 = (i0 + 1) % NB
        fr = u - np.floor(u)
        dr = dr_tab[i0] * (1.0 - fr) + dr_tab[i1] * fr
        dy = dy_tab[i0] * (1.0 - fr) + dy_tab[i1] * fr
        t = np.clip(s / max(1e-6, mezcla), 0.0, 1.0)
        w = t * t * (3.0 - 2.0 * t)          # 0 en el borde del corte, 1 arriba
        k = 1.0 - w
        afecta = (k > 1e-6) & (s > -0.05)
        bdmask = bordes[id(p)]
        if not afecta.any() and not bdmask.any():
            continue
        r = np.hypot(Q[:, 0] - cx, Q[:, 2] - cz)
        r_new = r + k * dr
        y_new = Q[:, 1] + k * dy
        Qn = Q.copy()
        Qn[:, 0] = cx + r_new * np.sin(th)
        Qn[:, 1] = y_new
        Qn[:, 2] = cz + r_new * np.cos(th)
        for bi in np.where(bdmask)[0]:
            ti = float(th[bi])
            hh = haz(aro_seg, ti)
            if hh is not None:
                Qn[bi, 0] = cx + hh[0] * np.sin(ti)
                Qn[bi, 1] = hh[1]
                Qn[bi, 2] = cz + hh[0] * np.cos(ti)
        dmax = max(dmax, float(np.linalg.norm(Qn - Q, axis=1).max()))
        if movidos is not None:
            movidos[p[0]] = np.linalg.norm(Qn - Q, axis=1) > 0.0
        p[1] = Qn
        nb_mod += int(afecta.sum())
    # verificacion geometrica: hueco real de los vertices del borde respecto al aro
    hueco = 0.0; n_borde = 0
    for p in todas:
        if p[4] != "piel":
            continue
        Q = np.asarray(p[1], float)
        if len(Q) == 0:
            continue
        for q in Q[bordes[id(p)]]:
            ti = float(np.arctan2(q[0] - cx, q[2] - cz))
            hh = haz(aro_seg, ti)
            if hh is None:
                continue
            n_borde += 1
            hueco = max(hueco, float(np.hypot(np.hypot(q[0] - cx, q[2] - cz) - hh[0],
                                              q[1] - hh[1])))
    estado = "PASS" if hueco <= 0.05 else "REVISAR"
    print("ajuste del cuello: %d vertices de piel llevados al aro del cuerpo (mezcla %.1f u, "
          "desplazamiento max %.2f u; %d/%d angulos con borde de corte)" % (
              nb_mod, mezcla, dmax, int(valid.sum()), NB))
    print("verificacion cuello: borde %d v, hueco_max %.4f u, desplazamiento_max %.2f u -> %s" % (
        n_borde, hueco, dmax, estado))
    return nb_mod, dmax


def coloriza_ojos(base, color):
    """Aplica eye_color_sub_XX (dt00) sobre la esclera/iris neutro del mod.

    El runtime P6M dibuja los globos con una sola textura, pero PES 2021 combina
    eye_sclera_bsm (esclera + iris neutro + pupila) con eye_color_sub_XX (color del iris).
    Ambas comparten UV y centro: se sustituye el disco del iris (radio 0..0.53 del
    semiancho, con fundido 0.45..0.53 sobre la esclera) por el color real de dt00; el
    resto de la textura (esclera, venas y pupila) queda tal cual.
    """
    from PIL import Image
    import numpy as np
    if base.size != color.size:
        color = color.resize(base.size, Image.LANCZOS)
    a = np.array(base.convert("RGBA"), np.float32)
    b = np.array(color.convert("RGBA"), np.float32)
    h, w = a.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    r = np.hypot((xx - (w - 1) * 0.5) / (w * 0.5),
                 (yy - (h - 1) * 0.5) / (h * 0.5))
    al = np.clip((0.53 - r) / 0.08, 0.0, 1.0)[..., None]
    a[..., :3] = a[..., :3] * (1.0 - al) + b[..., :3] * al
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGBA")


def caja_abertura(pols, reja=1024):
    """Caja de la mayor zona visible conectada: los poligonos (convexos) se pintan en una rejilla
    sobre la caja de todos, para que no cuenten las rendijas sueltas que deja el recorte en las
    juntas de los tapadores. Igual que ojo_caja en pes2021face.c."""
    A = np.vstack([np.array(p) for p in pols])
    a0, a1 = A.min(0), A.max(0)
    paso = (a1 - a0).max() / reja
    w, h = int(np.ceil((a1[0] - a0[0]) / paso)), int(np.ceil((a1[1] - a0[1]) / paso))
    g = bytearray(w * h)
    for q in pols:
        ys = [p[1] for p in q]
        r = int(np.ceil((min(ys) - a0[1]) / paso - 0.5))
        while r < h and a0[1] + (r + 0.5) * paso <= max(ys):
            y = a0[1] + (r + 0.5) * paso
            xs = [a[0] + (y - a[1]) / (b[1] - a[1]) * (b[0] - a[0])
                  for a, b in zip(q, q[1:] + q[:1]) if (a[1] - y) * (b[1] - y) <= 0 and a[1] != b[1]]
            if xs and r >= 0:
                c = max(0, int(np.ceil((min(xs) - a0[0]) / paso - 0.5)))
                while c < w and a0[0] + (c + 0.5) * paso <= max(xs):
                    g[r * w + c] = 1
                    c += 1
            r += 1
    mejor, caja = 0, None
    for s in range(w * h):
        if g[s] != 1:
            continue
        pila, comp = [s], []
        g[s] = 2
        while pila:
            i = pila.pop()
            r, c = divmod(i, w)
            comp.append((c, r))
            for ok, v in ((c > 0, i - 1), (c < w - 1, i + 1), (r > 0, i - w), (r < h - 1, i + w)):
                if ok and g[v] == 1:
                    g[v] = 2
                    pila.append(v)
        if len(comp) > mejor:
            C = np.array(comp)
            mejor, caja = len(comp), (a0 + C.min(0) * paso, a0 + (C.max(0) + 1) * paso)
    return caja


def centra_iris(todas, ox):
    """Lleva el centro del iris (uv 0.5, 0.5: el de coloriza_ojos) al centro de la caja de la
    abertura visible de cada ojo: la parte del globo que no tapan piel ni eyeline vistas de
    frente (frente = -z del cuerpo). Recorte exacto de poligonos; igual que pes2021face.c."""
    def tris(tipos):
        for _n, Q, _U, J, t in todas:
            if t in tipos:
                V = np.c_[Q[:, 0] - ox, Q[:, 1], -Q[:, 2]]      # (lateral, alto, fondo)
                for tri in J:
                    yield V[tri]

    def plano(T):
        M = np.c_[T[:, :2], np.ones(3)]
        return np.linalg.solve(M, T[:, 2]) if abs(np.linalg.det(M)) > 1e-12 else None

    def parte(pol, h):
        dentro, fuera = [], []
        for i, a in enumerate(pol):
            b = pol[(i + 1) % len(pol)]
            da, db = h[0] * a[0] + h[1] * a[1] + h[2], h[0] * b[0] + h[1] * b[1] + h[2]
            (dentro if da >= 0 else fuera).append(a)
            if (da >= 0) != (db >= 0):
                c = a + da / (da - db) * (b - a)
                dentro.append(c)
                fuera.append(c)
        return dentro, fuera

    def area(pol):
        if len(pol) < 3:
            return 0.0
        P = np.array(pol)
        return abs(np.dot(P[:, 0], np.roll(P[:, 1], -1)) - np.dot(P[:, 1], np.roll(P[:, 0], -1)))

    tapadores = [(T, plano(T)) for T in tris(("piel", "eyeline"))]
    tapadores = [(T, q) for T, q in tapadores if q is not None]
    caja = np.array([[T[:, :2].min(0), T[:, :2].max(0)] for T, _ in tapadores])
    for k, (nombre, Q, U, J, tipo) in enumerate(todas):
        if tipo != "ojos":
            continue
        U = np.array(U, float)
        V = np.c_[Q[:, 0] - ox, Q[:, 1], -Q[:, 2]]
        for lado in (0, 1):
            mios = J[(V[J][:, :, 0].sum(1) > 0) == bool(lado)]
            visibles = []
            for tri in mios:
                E = V[tri]
                qe = plano(E)
                if qe is None:
                    continue
                cur = [[E[0, :2], E[1, :2], E[2, :2]]]
                lo, hi = E[:, :2].min(0), E[:, :2].max(0)
                for m in np.nonzero((caja[:, 1] > lo).all(1) & (caja[:, 0] < hi).all(1))[0]:
                    T, qo = tapadores[m]
                    hs = []
                    for j in range(3):
                        a, b, c = T[j, :2], T[(j + 1) % 3, :2], T[(j + 2) % 3, :2]
                        h = np.array([-(b[1] - a[1]), b[0] - a[0], 0.0])
                        h[2] = -(h[0] * a[0] + h[1] * a[1])
                        hs.append(-h if h[0] * c[0] + h[1] * c[1] + h[2] < 0 else h)
                    hs.append(qo - qe)                            # tapador delante
                    sig = []
                    for pol in cur:
                        resto, trozos = pol, []
                        for h in hs:
                            resto, fuera = parte(resto, h)
                            trozos.append(fuera)
                            if area(resto) == 0.0:
                                sig.append(pol)                   # no lo toca
                                break
                        else:
                            sig.extend(t for t in trozos if area(t) > 1e-14)
                    cur = sig
                    if not cur:
                        break
                visibles.extend(cur)
            caja_v = caja_abertura(visibles) if visibles else None
            if caja_v is None:
                continue
            centro = 0.5 * (caja_v[0] + caja_v[1])
            mejor = None
            for tri in mios:
                E = V[tri]
                M = np.c_[E[1, :2] - E[0, :2], E[2, :2] - E[0, :2]]
                if abs(np.linalg.det(M)) < 1e-12:
                    continue
                s, w = np.linalg.solve(M, centro - E[0, :2])
                if s < -1e-9 or w < -1e-9 or s + w > 1 + 1e-9:
                    continue
                z = E[0, 2] + s * (E[1, 2] - E[0, 2]) + w * (E[2, 2] - E[0, 2])
                if mejor is None or z > mejor[0]:
                    uv = U[tri[0]] + s * (U[tri[1]] - U[tri[0]]) + w * (U[tri[2]] - U[tri[0]])
                    mejor = (z, uv)
            if mejor is None:
                continue
            d = 0.5 - mejor[1]
            U[np.unique(mios)] += d
            print("ojo %d: iris centrado en la abertura (du %.4f dv %.4f)" % (lado, d[0], d[1]))
        todas[k][2] = U


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cara", help="face_high.fmdl")
    ap.add_argument("pelo", help="hair_high.fmdl (o '-' para no poner pelo)")
    ap.add_argument("salida", help="salida .p6m")
    ap.add_argument("--piel", required=True, help="PNG de la piel (face_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--piel-tono", type=int, default=None, choices=(0, 1, 2, 3),
                    help="tono de piel PES 6 aplicado SOLO a la piel de la textura: "
                         "0 blanca, 1 triguena, 2 morena, 3 negra; conserva labios, pelo, "
                         "ojos, cejas, barba y detalles finos (por defecto no se toca)")
    ap.add_argument("--pelo-png", help="PNG del pelo (hair_parts_bsm_alp.ftex -> ftex_png.py)")
    ap.add_argument("--oclusion", help="PNG de eye_occlusion_alp.ftex (BC7) para la malla de "
                                        "oclusion del ojo (pieza 6)")
    ap.add_argument("--pestanas-png", help="PNG de face_eyelash_alp.ftex de dt00 (DXT5 512x256) "
                                           "para la malla de pestañas (pieza 5); obligatorio si "
                                           "se incluyen pestañas")
    ap.add_argument("--pestanas-atest", type=int, default=32,
                    help="umbral alfa GEQUAL del material de pestañas (por defecto 32)")
    ap.add_argument("--sin-detalles", action="store_true",
                    help="no incluir eyeline, pestañas ni oclusion (piezas 1/3/5/6)")
    ap.add_argument("--pestanas-dx", type=float, default=0.0,
                    help="desplazamiento extra de pestañas (por defecto 0: geometria original "
                         "del FMDL sin moverla)")
    ap.add_argument("--oclusion-alfa", type=float, default=1.0,
                    help="factor de alfa de la textura de oclusion del ojo (por defecto 1.0: "
                         "alfa original de eye_occlusion_alp.ftex)")
    ap.add_argument("--sin-pestanas", action="store_true", help="no incluir la pieza 5 (pestañas)")
    ap.add_argument("--sin-eyeline", action="store_true", help="no incluir las piezas 1/3 (eyeline)")
    ap.add_argument("--sin-oclusion", action="store_true", help="no incluir la pieza 6 (oclusion)")
    ap.add_argument("--sin-pelo", action="store_true", help="no incluir las mallas del pelo")
    ap.add_argument("--pes2020", action="store_true",
                    help="cara oficial de PES 2020: omite fox_head_shell_mat y fox_hair_decal_mat "
                         "(capa de cara/mechones del pelo PES 2020); no afecta a caras PES 2021")
    ap.add_argument("--sin-cuello", action="store_true", help="no incluir la pieza 0 (solo la pieza 2)")
    ap.add_argument("--oral", help="oral.fmdl (dientes/boca interior PES 2021)")
    ap.add_argument("--oral-png", help="PNG de oral_bsm.ftex (512x512 DXT1) para --oral")
    ap.add_argument("--sin-oral", action="store_true", help="no incluir oral.fmdl aunque exista")
    ap.add_argument("--bajar-dientes-superiores", type=float, default=None,
                    help="desplaza hacia abajo (hacia el labio inferior) los dientes superiores "
                         "del oral.fmdl, en unidades de cara del juego/P6M; si se omite usa el "
                         "preset de la cara oficial (30 u para Ronaldinho 134845/141591; 0 en "
                         "el resto). Mueve el componente conexo de dientes superiores (peso "
                         "sk_head) sin tocar UV ni morphs")
    ap.add_argument("--bajar-dientes-inferiores", type=float, default=None,
                    help="desplaza hacia abajo los componentes de dientes inferiores del "
                         "oral.fmdl (peso skf_jaw), en unidades de cara del juego/P6M; si se "
                         "omite usa el preset de la cara oficial (10 u para Ronaldinho "
                         "134845/141591; 0 en el resto); sin tocar UV ni morphs")
    ap.add_argument("--ojos-fmdl", help="eye_new.fmdl / eye.fmdl comun (globos oculares PES 2021)")
    ap.add_argument("--ojos-png", help="PNG de eye_sclera_bsm.ftex para --ojos-fmdl")
    ap.add_argument("--ojos-color", help="PNG de eye_color_sub_XX.ftex (dt00) para dar color real "
                                         "al iris; se compone con eye_sclera en el disco del iris")
    ap.add_argument("--face-diff", help="face_diff.bin de la cara: escala y posicion de los ojos")
    ap.add_argument("--sin-ojos", action="store_true", help="no incluir globos oculares")
    ap.add_argument("--sin-morphs", action="store_true",
                    help="no hornear los 15 gestos del juego (boca/ojos/cejas) desde el rig del FMDL")
    ap.add_argument("--morph-tabla", help="JSON de gestos PES 6 a usar (por defecto gestos_pes6.json)")
    ap.add_argument("--pelo-atest", type=int, default=64,
                    help="umbral de alfa (0..255, GEQUAL) del material del pelo para el recorte "
                         "alpha-test (por defecto 64; mas alto corta mas mechones)")
    ap.add_argument("--down", type=float, default=None,
                    help="bajada de la cara en unidades del cuerpo para acortar el cuello visible "
                         "(por defecto %.1f; p.ej. 8, 12 o 16)" % DOWN_DEF)
    ap.add_argument("--corte-nico", action="store_true",
                    help="compatibilidad: recortar por la curva de Nico (ya es el modo por defecto)")
    ap.add_argument("--corte-y", type=float, default=None,
                    help="corte horizontal y >= Y en coordenadas del cuerpo (modo legado)")
    ap.add_argument("--ajuste-cuello", action="store_true",
                    help="compatibilidad: la alineacion uniforme al aro ya es el modo por defecto")
    ap.add_argument("--sin-ajuste-cuello", action="store_true",
                    help="no alinear el borde del corte con el aro del cuello del cuerpo")
    ap.add_argument("--sin-corte", action="store_true",
                    help="no recortar: pieza 0 completa (cuello/pecho de PES 2021, modo unificado antiguo)")
    ap.add_argument("--corte-pelo", action="store_true", help="aplicar el corte tambien al pelo")
    ap.add_argument("--cuerpo", help="P6M FULL del cuerpo donde fusionar la cabeza (opcional)")
    ap.add_argument("--hueso", default="t1_16", help="hueso de la cabeza en el SKEL del cuerpo (t1_16)")
    ap.add_argument("--escala-xz", type=float, default=None,
                    help="escala horizontal (x,z) de la cara/pelo; si no se pasa, se ajusta "
                         "automaticamente (por defecto %.2f)" % SXZ_DEF)
    ap.add_argument("--sin-auto-ajuste", action="store_true",
                    help="no buscar el ajuste global automatico al aro; usa solo down/escala/offset")
    ap.add_argument("--pitch", type=float, default=None,
                    help="giro rigido de cabeceo en grados para dejar la cara al frente en "
                         "reposo (por defecto %.1f; 0 = sin giro)" % PITCH_DEF)
    ap.add_argument("--offset", default=None,
                    help="x,y,z en espacio del cuerpo (por defecto: %.2f, auto, %.2f)" % (OX_DEF, OZ_DEF))
    a = ap.parse_args()

    M = F.fmdl_normales(a.cara)
    try:
        nombres_f = F.materiales(a.cara)
    except Exception:
        nombres_f = []
    rig_bones, rig_weights = ([], [])
    if not a.sin_morphs:
        rig_bones, rig_weights = F.rig(a.cara)
    # Clasificacion de las mallas de face_high.fmdl por NOMBRE de material (PES 2019-2021):
    # el orden de mallas cambia entre mods (p.ej. Valderrama: 0 cuello, 2 cabeza, 1/3
    # eyeline, 4 collar_ao, 5 pestañas, 6 oclusion; Falcao: 4 pestañas, 5 collar_ao).
    # No se usan indices fijos salvo el respaldo antiguo si el FMDL no expone nombres.
    mallas = []
    for k, (P, U, I, mat, N) in enumerate(M):
        nm = nombres_f[mat].lower() if 0 <= mat < len(nombres_f) else ""
        mallas.append(dict(k=k, P=P, U=U, I=I, mat=mat, nm=nm, N=N))
    if nombres_f:
        pieles = [x for x in mallas if x["P"] is not None and
                  ("skin" in x["nm"] or "piel" in x["nm"])]
        pieles.sort(key=lambda x: len(x["I"]), reverse=True)
        if not pieles:
            raise SystemExit("no encuentro malla de piel (fox_skin_mat) en %s" % a.cara)
        cab = pieles[0]                       # cabeza: la malla de piel con mas triangulos
        cuello = pieles[1] if len(pieles) > 1 else None
        eyelines = [x for x in mallas if x["P"] is not None and "eyeline" in x["nm"]]
        pestanas = [x for x in mallas if x["P"] is not None and
                    ("eyelash" in x["nm"] or "pestana" in x["nm"])]
        oclusiones = [x for x in mallas if x["P"] is not None and
                      ("occlusion" in x["nm"] or "oclusion" in x["nm"] or "eyeoccl" in x["nm"])]
        ignoradas = [x["nm"] for x in mallas if x["P"] is not None and x not in pieles
                     and x not in eyelines and x not in pestanas and x not in oclusiones]
        if ignoradas:
            print("face: se omiten mallas auxiliares: %s" % ", ".join(sorted(set(ignoradas))))
    else:
        # Respaldo antiguo por orden de mallas (sin tabla de nombres en el FMDL).
        cab = mallas[2] if len(mallas) > 2 else mallas[0]
        cuello = mallas[0] if len(mallas) > 0 else None
        eyelines = [mallas[i] for i in (1, 3) if i < len(mallas) and mallas[i]["P"] is not None]
        pestanas = [mallas[5]] if len(mallas) > 5 and mallas[5]["P"] is not None else []
        oclusiones = [mallas[6]] if len(mallas) > 6 and mallas[6]["P"] is not None else []
    P2 = F.transforma(cab["P"])
    U2 = np.asarray(cab["U"], float)
    I2 = np.asarray(cab["I"], np.uint32)
    chin, crown = float(P2[:, 1].min()), float(P2[:, 1].max())
    s_alinea = (222.0 + 1320.0) / (crown - chin) if crown > chin else 1.0
    sy = s_alinea / 16.0                      # menton/ coronilla PSP: 1542 unidades
    piezas = [["cara", P2, U2, I2, "piel", cab["N"]]]
    pesos_pza = {}
    if not a.sin_morphs and rig_weights:
        pesos_pza["cara"] = (rig_weights[cab["k"]], None)   # todos los vertices activos

    if not a.sin_cuello and cuello is not None:
        P0 = F.transforma(cuello["P"])
        U0 = np.asarray(cuello["U"], float)
        T0 = np.asarray(cuello["I"], np.uint32)
        comps = F.componentes(P0, T0)
        print("pieza 0: %d componentes (cuello/pecho + ovalo del ojo), %d tri" % (len(comps), len(T0)))
        piezas.append(["pieza0", P0, U0, T0, "piel", cuello["N"]])
        if not a.sin_morphs and rig_weights:
            # pieza 0 = cuello/pecho (no se mueve con gestos) + parche de ojo (58 v, huesos
            # de parpado/orbicularis): solo se anima el componente pequeno.
            mk = np.zeros(len(P0), bool)
            if comps:
                mk[np.array(min(comps, key=len), int)] = True
            pesos_pza["pieza0"] = (rig_weights[cuello["k"]], mk)

    bajar_sup = a.bajar_dientes_superiores
    bajar_inf = a.bajar_dientes_inferiores
    if (bajar_sup is None or bajar_inf is None) and a.oral and a.oral != "-" and not a.sin_oral and a.oral_png:
        preset_d = preset_dientes(a.cara, a.oral)
        if preset_d:
            nombre_preset, p_sup, p_inf = preset_d
            if bajar_sup is None:
                bajar_sup = p_sup
            if bajar_inf is None:
                bajar_inf = p_inf
            print("preset dientes %s: superiores %.2f u, inferiores %.2f u hacia abajo" % (
                nombre_preset, bajar_sup, bajar_inf))
    if bajar_sup is None:
        bajar_sup = 0.0
    if bajar_inf is None:
        bajar_inf = 0.0
    dientes_sup = None
    dientes_inf = None
    if (bajar_sup or bajar_inf) and (not a.oral or a.oral == "-" or a.sin_oral):
        ap.error("--bajar-dientes-superiores/inferiores necesita oral.fmdl (no se puede usar con --sin-oral)")
    if a.oral and a.oral != "-" and a.oral_png and not a.sin_oral:
        O = F.fmdl(a.oral)
        Po = F.transforma(O[0][0]); Uo = np.asarray(O[0][1], float)
        Io = np.asarray(O[0][2], np.uint32)
        piezas.append(["oral", Po, Uo, Io, "oral"])
        rob_b, rob_w = F.rig(a.oral)
        if bajar_sup or bajar_inf:
            if not np.array_equal(np.unique(Io.ravel()), np.arange(len(Po), dtype=np.uint32)):
                raise SystemExit("oral.fmdl con vertices sin usar: no se puede identificar el componente de dientes")
            bnames_or = [b["name"] for b in rob_b]
            comps_or = F.componentes(Po, Io)
            if bajar_sup:
                if "sk_head" not in bnames_or:
                    raise SystemExit("oral.fmdl sin hueso sk_head: no se puede identificar el componente de dientes")
                sh = rob_w[0][:, bnames_or.index("sk_head")]
                cabezas = [c for c in comps_or if float(sh[c].mean()) > 0.5]
                if not cabezas:
                    raise SystemExit("oral.fmdl sin componente de dientes superiores (sk_head)")
                csup = max(cabezas, key=lambda vs: (float(Po[vs][:, 0].max()), len(vs)))
                dientes_sup = np.zeros(len(Po), bool)
                dientes_sup[csup] = True
                print("dientes superiores: componente %d v (sk_head) desplazado %.2f u hacia abajo" % (
                    len(csup), bajar_sup))
            if bajar_inf:
                if "skf_jaw" not in bnames_or:
                    raise SystemExit("oral.fmdl sin hueso skf_jaw: no se puede identificar el componente de dientes")
                sj = rob_w[0][:, bnames_or.index("skf_jaw")]
                mandibula = [c for c in comps_or if float(sj[c].mean()) > 0.5]
                if not mandibula:
                    raise SystemExit("oral.fmdl sin componentes de dientes inferiores (skf_jaw)")
                dientes_inf = np.zeros(len(Po), bool)
                for c in mandibula:
                    dientes_inf[c] = True
                print("dientes inferiores: %d componentes, %d v (skf_jaw) desplazados %.2f u hacia abajo" % (
                    len(mandibula), int(dientes_inf.sum()), bajar_inf))
        if not a.sin_morphs:
            bnames0 = [b["name"] for b in rig_bones]
            Wo = np.zeros((len(Po), len(bnames0)), np.float32)
            for j, b in enumerate(rob_b):
                if b["name"] in bnames0 and j < rob_w[0].shape[1]:
                    Wo[:, bnames0.index(b["name"])] = rob_w[0][:, j]
            pesos_pza["oral"] = (Wo, None)
        print("oral: oral.fmdl (%d v, %d tri) dientes/boca interior" % (len(Po), len(Io)))

    if a.ojos_fmdl and a.ojos_png and not a.sin_ojos:
        if not a.face_diff:
            print("aviso: ojos sin --face-diff; no se colocan (sin heuristica)", file=sys.stderr)
        else:
            E = F.fmdl(a.ojos_fmdl)
            Praw = np.asarray(E[0][0], float)
            Ue = np.asarray(E[0][1], float)
            Ie = np.asarray(E[0][2], np.uint32)
            rb, rw = F.rig(a.ojos_fmdl)
            fd = FD.lee(a.face_diff)
            Poj, vis, info = FD.aplica_ojos(Praw, [b["name"] for b in rb], rw[0], fd)
            if not vis:
                print("ojos: %s oculta los globos (centro y=%.2f); no se anaden" % (
                    os.path.basename(a.face_diff), info["L"]["center"][1]))
            else:
                Pe = F.transforma(Poj)
                piezas.append(["ojos", Pe, Ue, Ie, "ojos"])
                print("ojos: %s (%d v, %d tri) colocados con face_diff (escala %.3f, L %s R %s)" % (
                    os.path.basename(a.ojos_fmdl), len(Pe), len(Ie), info["scale"],
                    np.round(info["L"]["center"], 4), np.round(info["R"]["center"], 4)))

    if not a.sin_detalles:
        nombres_pest, nombres_eyeline, nombres_ocl = [], [], []
        # eyeline: linea humeda de los parpados; su material original usa un cubemap
        # head_wet_cbm que no viene en el mod -> color oscuro delgado. Se incluyen todas
        # las mallas con material eyeline (normalmente dos, una por ojo).
        if not a.sin_eyeline:
            for x in eyelines:
                nm_p = "eyeline%d" % x["k"]
                piezas.append([nm_p, F.transforma(x["P"]), np.asarray(x["U"], float),
                               np.asarray(x["I"], np.uint32), "eyeline", x["N"]])
                nombres_eyeline.append(nm_p)
        # pestañas: usan la textura real face_eyelash_alp.ftex de dt00 (sin atlas procedural)
        if pestanas and not a.sin_pestanas:
            if not a.pestanas_png:
                sys.exit("faltan pestañas del modelo: pasa --pestanas-png con "
                         "face_eyelash_alp.ftex de dt00 decodificado (no se usa atlas procedural)")
            for j, x in enumerate(pestanas):
                nm_p = "pestanas" if len(pestanas) == 1 else "pestanas%d" % j
                piezas.append([nm_p, F.transforma(x["P"]), np.asarray(x["U"], float),
                               np.asarray(x["I"], np.uint32), "pestanas", x["N"]])
                nombres_pest.append(nm_p)
        # oclusion del ojo (dos tarjetas): solo con textura eye_occlusion_alp
        if oclusiones and a.oclusion and not a.sin_oclusion:
            for j, x in enumerate(oclusiones):
                nm_p = "oclusion" if len(oclusiones) == 1 else "oclusion%d" % j
                piezas.append([nm_p, F.transforma(x["P"]), np.asarray(x["U"], float),
                               np.asarray(x["I"], np.uint32), "oclusion", x["N"]])
                nombres_ocl.append(nm_p)
        elif oclusiones and not a.sin_oclusion:
            print("aviso: sin --oclusion no se incluye la oclusion del ojo", file=sys.stderr)
        print("detalles de ojos: eyeline %s, pestañas %s%s" % (
            ",".join(str(x["k"]) for x in eyelines) or "-",
            ",".join(str(x["k"]) for x in pestanas) or "-",
            ", oclusion %s" % ",".join(str(x["k"]) for x in oclusiones) if a.oclusion else ""))
        if not a.sin_morphs and rig_weights:
            for nm_p, kk in ([(n, eyelines[j]["k"]) for j, n in enumerate(nombres_eyeline)] +
                             [(n, pestanas[j]["k"]) for j, n in enumerate(nombres_pest)] +
                             [(n, oclusiones[j]["k"]) for j, n in enumerate(nombres_ocl)]):
                if any(p[0] == nm_p for p in piezas):
                    pesos_pza[nm_p] = (rig_weights[kk], None)

    if a.pelo and a.pelo != "-" and not a.sin_pelo:
        H = F.fmdl_normales(a.pelo)
        try:
            nombres_h = F.materiales(a.pelo)
        except Exception:
            nombres_h = []
        n_cul = 0
        # Solo el material de pelo (fox_hair_mat) se dibuja; el cuero cabelludo/shell,
        # el anillo o choker (goggle/frame/boots/collar/head_shell) y el scalp se omiten.
        nombres_validos = [nombres_h[mat].lower() for P, _U, _I, mat, _N in H
                           if P is not None and 0 <= mat < len(nombres_h)]
        hay_nombre_pelo = any("hair" in n for n in nombres_validos)
        for k, (P, U, I, mat, Nraw) in enumerate(H):
            if P is None:
                continue
            nm = nombres_h[mat].lower() if 0 <= mat < len(nombres_h) else ""
            # Diferencia exclusiva de caras oficiales de PES 2020 (--pes2020; lo activa
            # pes2021_a_p6m.py cuando el FTEX de piel es BC7 troceado): fox_head_shell_mat
            # es una copia de la superficie de la cara mapeada al atlas de pelo (tapa
            # mejillas/boca) y fox_hair_decal_mat es una capa de mechones sobre la cara;
            # ambos se omiten. En PES 2021 (p. ej. Falcao) el head_shell es el casquete
            # interior y se conserva.
            if a.pes2020 and ("head_shell" in nm or ("decal" in nm and "hair" in nm)):
                tipo = "collar"
            elif "hair" in nm or "head_shell" in nm:
                tipo = "pelo"          # pelo (y casquete interior PES 2021) con alpha-test
            elif "skin" in nm or "scalp" in nm:
                tipo = "piel"          # cuero cabelludo (fox_skin_mat): casquete con textura de piel
            elif ("shell" in nm or "head" in nm or
                  "goggle" in nm or "frame" in nm or "boots" in nm or "collar" in nm):
                tipo = "collar"
            elif not nm or not hay_nombre_pelo:
                tipo = ("piel" if k == 0 else "pelo" if k == 1 else "collar")
            else:
                print("aviso: material de pelo desconocido omitido: %s" % nm, file=sys.stderr)
                tipo = "collar"
            if tipo == "collar":
                n_cul += 1             # shell/anillo/choker: no se importa
                continue
            nombre_p = "cuero" if tipo == "piel" else "hair%d" % k
            piezas.append([nombre_p, F.transforma(P), np.asarray(U, float),
                           np.asarray(I, np.uint32), tipo, Nraw])
        print("pelo: %d malla(s) de pelo, %d de cuero cabelludo; %d auxiliar(es) omitida(s)" % (
            sum(1 for p in piezas if p[4] == "pelo"),
            sum(1 for p in piezas if p[4] == "piel" and p[0] == "cuero"), n_cul))

    body = P6M.read_p6m_file(a.cuerpo) if a.cuerpo else None
    bone_idx = None
    if body is not None:
        nombres = [b.get("name", "") for b in body.get("bones", [])]
        if a.hueso not in nombres:
            sys.exit("no encuentro el hueso %s en %s (hay: %s)" % (
                a.hueso, a.cuerpo, ", ".join(nombres[:20])))
        bone_idx = nombres.index(a.hueso)
        inv = np.array(body["bones"][bone_idx]["inv_bind"], float).reshape(4, 4)
        bind = np.linalg.inv(inv)
        bx, by, bz = (float(x) for x in bind[3, :3])
        tex_base = len(body.get("textures", []))
    else:
        bx, bz, by = BX_DEF, BZ_DEF, BY_DEF
        tex_base = 0
    # y_cuerpo = y_up*sy + oy con la correspondencia de la cara PSP (menton +222) y la
    # bajada --down para acortar la distancia entre menton y cuello.
    pitch = PITCH_DEF if a.pitch is None else float(a.pitch)
    down = DOWN_DEF if a.down is None else float(a.down)
    sxz = SXZ_DEF if a.escala_xz is None else float(a.escala_xz)
    ox, oz = OX_DEF, OZ_DEF
    if (not a.sin_auto_ajuste and not a.offset and a.down is None and
            a.escala_xz is None and a.corte_y is None and not a.sin_corte):
        piel_todo = [(Pq, Iq) for _pz in piezas for _nm, Pq, _Uq, Iq, tp in [_pz[:5]]
                     if tp == "piel" and Pq is not None and len(Iq)]
        down, sxz, ox, oz, rms0, max0, rms1, max1 = auto_ajuste_cuello(
            piel_todo, chin, sy, bx, by, bz, pitch, down, sxz, ox, oz)
        print("auto-ajuste cuello: down %.2f sxz %.3f ox %.3f oz %.3f  error_aro rms %.2f->%.2f u "
              "(max %.2f->%.2f u)" % (down, sxz, ox, oz, rms0, rms1, max0, max1))
    oy = -chin * sy + by - 222.0 / 16.0 - down
    if a.offset:
        ox, oy, oz = (float(x) for x in a.offset.split(","))

    def a_cuerpo(P):
        return np.c_[P[:, 2] / 16.0 * sxz + ox, P[:, 1] * sy + oy,
                      -P[:, 0] / 16.0 * sxz + oz]

    pivote = np.array([bx, by, bz], float)
    cp, sp = float(np.cos(np.radians(pitch))), float(np.sin(np.radians(pitch)))

    def rota_cabeza(Q):
        """Gira la cabeza (o un delta) alrededor del eje lateral X del pivote de la cabeza."""
        if abs(pitch) < 1e-9:
            return Q
        R = np.asarray(Q, float) - pivote
        out = R.copy()
        out[..., 1] = R[..., 1] * cp - R[..., 2] * sp
        out[..., 2] = R[..., 1] * sp + R[..., 2] * cp
        return out + pivote

    # Por defecto se recorta por la curva de Nico y se alinea el borde al aro del cuerpo
    # (el cuello/pecho de PES 2021 no se puede implementar encima del cuerpo PS2).
    corte_curva = None
    if a.corte_y is None and not a.sin_corte:
        corte_curva = lambda P: P[:, 1] - y_corte_nico(P[:, 2])

    todas = []
    W_morph = {}
    N_piezas = {}
    for pieza in piezas:
        nombre, P, U, I, tipo = pieza[:5]
        Nraw = pieza[5] if len(pieza) > 5 else None
        if len(I) == 0:
            continue
        Q = a_cuerpo(P)
        Q = rota_cabeza(Q)
        if nombre == "oral" and bajar_sup and dientes_sup is not None:
            Q[dientes_sup, 1] -= bajar_sup / 16.0
        if nombre == "oral" and bajar_inf and dientes_inf is not None:
            Q[dientes_inf, 1] -= bajar_inf / 16.0
        Nty = normales_autoras_a_cuerpo(Nraw, sxz, sy, cp, sp, pitch) if Nraw is not None else None
        J = np.asarray(I, np.uint32).reshape(-1, 3)
        if tipo == "pelo" and len(J):
            # fuera triangulos de area nula (tarjetas de plantilla sin usar en el FMDL)
            t0 = Q[J]
            area = np.linalg.norm(np.cross(t0[:, 1] - t0[:, 0], t0[:, 2] - t0[:, 0]), axis=1)
            J = J[area > 1e-8]
        if nombre == "pieza0":
            if corte_curva is None and a.corte_y is None:
                Q = ajusta_pecho_bajo_camisa(Q)
                Nty = None               # deformacion no rigida: normales de la geometria final
        if tipo == "pestanas" and a.pestanas_dx:
            Q[:, 2] -= a.pestanas_dx / 16.0
        if tipo == "oclusion":            # UVs originales -1..0 -> 0..1
            U = np.asarray(U, float) + np.array([1.0, 0.0])
        recortable = (tipo == "piel") or (tipo == "pelo" and a.corte_pelo)
        Wcut = None
        if nombre in pesos_pza:
            Wp, mkp = pesos_pza[nombre]
            actp = np.ones(len(Wp), bool) if mkp is None else mkp
            Wcut = Wp.astype(float) * actp[:, None]   # inactivos a 0; se interpolan al cortar
        if corte_curva is not None and recortable:
            if Wcut is not None and Nty is not None:
                Q, U, J, Wcut, Nty, fuera = recorta(Q, U, J, corte=corte_curva, W=Wcut, N=Nty)
            elif Wcut is not None:
                Q, U, J, Wcut, fuera = recorta(Q, U, J, corte=corte_curva, W=Wcut)
            elif Nty is not None:
                Q, U, J, Nty, fuera = recorta(Q, U, J, corte=corte_curva, N=Nty)
            else:
                Q, U, J, fuera = recorta(Q, U, J, corte=corte_curva)
            if fuera:
                print("%s: %d triangulos fuera (corte de Nico)" % (nombre, fuera))
        elif a.corte_y is not None and recortable:
            if Wcut is not None and Nty is not None:
                Q, U, J, Wcut, Nty, fuera = recorta(Q, U, J, yc=a.corte_y, W=Wcut, N=Nty)
            elif Wcut is not None:
                Q, U, J, Wcut, fuera = recorta(Q, U, J, yc=a.corte_y, W=Wcut)
            elif Nty is not None:
                Q, U, J, Nty, fuera = recorta(Q, U, J, yc=a.corte_y, N=Nty)
            else:
                Q, U, J, fuera = recorta(Q, U, J, yc=a.corte_y)
            if fuera:
                print("%s: %d triangulos bajo y=%.1f fuera" % (nombre, fuera, a.corte_y))
        if Wcut is not None:
            if Nty is not None:
                Q, U, J, Wcut, Nty = compacta(Q, U, J, W=Wcut, N=Nty)
            else:
                Q, U, J, Wcut = compacta(Q, U, J, W=Wcut)
            W_morph[nombre] = (Wcut, np.ones(len(Wcut), bool))
        else:
            if Nty is not None:
                Q, U, J, Nty = compacta(Q, U, J, N=Nty)
            else:
                Q, U, J = compacta(Q, U, J)
        todas.append([nombre, Q, U, J, tipo])
        N_piezas[nombre] = Nty

    # Alineacion uniforme del borde del corte al aro del cuello; con la cara atras
    # (OZ_DEF=5.0) el desplazamiento es pequeno y la pieza frontal no sobresale.
    movidos = {}
    if corte_curva is not None and not a.sin_ajuste_cuello:
        alinea_cuello_al_aro(todas, movidos=movidos)

    # las caras de piel deben mirar hacia fuera del centro de la cabeza
    centro = 0.5 * (P2.min(0) + P2.max(0))
    centro = rota_cabeza(a_cuerpo(centro[None, :]))[0]
    if not es_outward(todas[0][1], todas[0][3], centro):
        print("orientacion: invierto el winding de la cabeza")
        for p in todas:
            p[3] = invierte(p[3])

    # Las normales autoradas valen en los vertices que solo sufrieron transformacion
    # afin+rigida. En los triangulos tocados por la deformacion no rigida del cuello
    # (alinea_cuello_al_aro) la normal exacta es la geometrica de la malla final.
    for p in todas:
        nombre, Q, U, J, tipo = p[:5]
        Nty = N_piezas.get(nombre)
        mv = movidos.get(nombre)
        if Nty is None or mv is None or not mv.any() or len(J) == 0:
            continue
        J64 = np.asarray(J, np.int64).reshape(-1, 3)
        recalc = np.zeros(len(Q), bool)
        inc = mv[J64].any(1)
        recalc[np.unique(J64[inc].ravel())] = True
        if recalc.any():
            Ng = normales(np.asarray(Q, float), J64)
            # En triangulos degenerados (area 0, p.ej. pestañas/pliegues) la normal
            # geometrica es cero: se conserva la normal autorada exacta de esos
            # vertices en vez de sustituirla por un vector nulo.
            ok = np.linalg.norm(Ng, axis=1) > 1e-12
            sel = recalc & ok
            if sel.any():
                Nty = np.asarray(Nty, float).copy()
                Nty[sel] = Ng[sel]
                N_piezas[nombre] = Nty

    # atlas/materiales: piel hasta 1024 (detalles finos del ojo pintado), pelo 1024 con
    # alpha-test, pestañas, eyeline y oclusion del ojo (datos PES 2021; texturas de las
    # piezas auxiliares: pestañas procedural si falta face_eyelash_alp.tga, eye_occlusion
    # del mod via --oclusion, eyeline con color oscuro porque su cubemap no viene).
    from PIL import Image
    piel = Image.open(a.piel).convert("RGBA")
    if max(piel.size) > 1024:
        piel = piel.resize((1024, 1024), Image.LANCZOS)
    if a.piel_tono is not None:
        piel, tinfo = TP.aplica_tono(piel, a.piel_tono)
        TP.imprime_info(tinfo)
    # La malla de piel (fox_skin_mat) es opaca: algunos mods PES 2019-2021 (p.ej. Falcao
    # 2012) traen alfa 0 en la piel y 255 solo en el pelo pintado dentro de
    # face_bsm_alp; el material no usa ese canal para recortar. Forzar alfa 255 evita que
    # el alpha-test del runtime/visor borre toda la cara.
    piel.putalpha(255)
    textures, mats, mat_local = [], [], {}

    def add_mat(nombre, tex, **kw):
        mat_local[nombre] = len(mats)
        mats.append(P6M.mat_default(nombre, tex=tex, **kw))

    textures.append(dict(w=piel.width, h=piel.height, rgba=piel.tobytes()))
    add_mat("cara", tex_base + 0)
    mat_local["piel"] = mat_local.pop("cara")
    print("atlas piel: %dx%d" % (piel.width, piel.height))

    if any(p[4] == "oral" for p in todas):
        oralim = Image.open(a.oral_png).convert("RGBA")
        if max(oralim.size) > 1024:
            oralim = oralim.resize((1024, 1024), Image.LANCZOS)
        textures.append(dict(w=oralim.width, h=oralim.height, rgba=oralim.tobytes()))
        add_mat("oral", tex_base + len(textures) - 1, atest=0, blend=0)
        print("oral: textura %dx%d (dientes/boca interior)" % (oralim.width, oralim.height))

    if any(p[4] == "ojos" for p in todas):
        ojim = Image.open(a.ojos_png).convert("RGBA")
        if a.ojos_color:
            ocol = Image.open(a.ojos_color).convert("RGBA")
            ojim = coloriza_ojos(ojim, ocol)
            print("ojos: iris coloreado con %s" % os.path.basename(a.ojos_color))
        if max(ojim.size) > 1024:
            ojim = ojim.resize((1024, 1024), Image.LANCZOS)
        textures.append(dict(w=ojim.width, h=ojim.height, rgba=ojim.tobytes()))
        add_mat("ojos", tex_base + len(textures) - 1, atest=0, blend=0)
        print("ojos: textura %dx%d (eye_sclera%s)" % (
            ojim.width, ojim.height, "+color_sub" if a.ojos_color else ""))

    hay_pelo = any(p[4] == "pelo" for p in todas)
    if hay_pelo:
        if a.pelo_png:
            pelo = Image.open(a.pelo_png).convert("RGBA")
            if max(pelo.size) > 1024:
                pelo = pelo.resize((1024, 1024), Image.LANCZOS)
            textures.append(dict(w=pelo.width, h=pelo.height, rgba=pelo.tobytes()))
            ref = max(0, min(255, int(a.pelo_atest)))
            add_mat("pelo", tex_base + len(textures) - 1,
                    atest=1, atest_func=7, atest_ref=ref, atest_mask=0xFF, blend=0)
            print("atlas pelo: %dx%d  alpha-test GEQUAL %d" % (pelo.width, pelo.height, ref))
        else:
            print("aviso: sin --pelo-png el pelo sale sin textura", file=sys.stderr)
            add_mat("pelo", -1)

    if any(p[4] == "pestanas" for p in todas):
        if not a.pestanas_png:
            sys.exit("faltan pestañas: --pestanas-png con face_eyelash_alp.ftex de dt00")
        pest = Image.open(a.pestanas_png).convert("RGBA")
        if max(pest.size) > 1024:
            pest = pest.resize((1024, 1024), Image.LANCZOS)
        textures.append(dict(w=pest.width, h=pest.height, rgba=pest.tobytes()))
        ref = max(0, min(255, int(a.pestanas_atest)))
        add_mat("pestanas", tex_base + len(textures) - 1,
                atest=1, atest_func=7, atest_ref=ref, atest_mask=0xFF, blend=0)
        print("pestañas: face_eyelash_alp %dx%d  alpha-test GEQUAL %d" % (
            pest.width, pest.height, ref))

    if any(p[4] == "eyeline" for p in todas):
        # eyeline_SG no tiene difusa: solo cubemap head_wet_cbm (reflejo). Se conserva su
        # geometria original y un color humedo oscuro; textura 1x1 para que el runtime P6M
        # pueda dibujarla (el visor y el GE usan TEX embebida por malla).
        ec = (18, 11, 9, 255)
        textures.append(dict(w=1, h=1, rgba=bytes(ec)))
        add_mat("eyeline", tex_base + len(textures) - 1,
                base_color=(0.07, 0.045, 0.035, 1.0))
        print("eyeline: piezas 1/3 originales, color humedo oscuro (material sin difusa)")

    if any(p[4] == "oclusion" for p in todas):
        ocl = Image.open(a.oclusion).convert("RGBA")
        if a.oclusion_alfa != 1.0:
            import numpy as _np
            arr = _np.array(ocl, dtype=_np.float32)
            arr[..., 3] = _np.clip(arr[..., 3] * max(0.0, a.oclusion_alfa), 0, 255)
            ocl = Image.fromarray(arr.astype(_np.uint8), "RGBA")
        textures.append(dict(w=ocl.width, h=ocl.height, rgba=ocl.tobytes()))
        add_mat("oclusion", tex_base + len(textures) - 1,
                atest=1, atest_func=7, atest_ref=1, atest_mask=0xFF,
                blend=1, blend_a=2, blend_b=3, blend_eq=0)
        print("oclusion del ojo: %dx%d (blend alfa sobre el ojo)" % (ocl.width, ocl.height))

    centra_iris(todas, ox)

    def bloque(tipo):
        Vs, Us, Is, Ns = [], [], [], []
        off = 0
        for nombre, Q, U, J, t in todas:
            if t != tipo:
                continue
            Vs.append(Q)
            Us.append(U)
            Is.append(J + off)
            Na = N_piezas.get(nombre)
            if Na is not None:
                if len(Na) != len(Q):
                    raise SystemExit("normales autoradas desalineadas en %s (%d != %d)" % (
                        nombre, len(Na), len(Q)))
                Na = np.asarray(Na, float)
                ln = np.linalg.norm(Na, axis=1)
                if not np.isfinite(ln).all() or (ln <= 0).any():
                    raise SystemExit("normal autorada nula o no finita en %s" % nombre)
                Ns.append(Na / ln[:, None])
            else:
                Ns.append(normales(Q, J))
            off += len(Q)
        if not Vs:
            return None
        V, U, I, N = np.vstack(Vs), np.vstack(Us), np.vstack(Is), np.vstack(Ns)
        return V, U, I, N

    def canales_morph(piece_base):
        """15 gestos P6M (gesture_0..14) por vertice, en espacio del cuerpo y con indices
        absolutos dentro del modelo final (base del cuerpo incluida si hay --cuerpo)."""
        if a.sin_morphs or not rig_bones or not W_morph:
            return [], 0
        Qc = next((p[1] for p in todas if p[0] == "cara"), None)
        if Qc is None or len(Qc) == 0:
            return [], 0
        altura = float(Qc[:, 1].max() - Qc[:, 1].min()) * 16.0
        if altura <= 0:
            return [], 0
        tabla = MR.carga_tabla(a.morph_tabla) if a.morph_tabla else MR.carga_tabla()
        T = MR.translaciones(altura, tabla)
        bnames = [b["name"] for b in rig_bones]
        nb = len(bnames)
        Tmat = np.zeros((nb, 15, 3), float)
        for bone, vec in T.items():
            if bone in bnames:
                Tmat[bnames.index(bone)] = vec
        # Deltas de cada pieza (piel, boca y piezas del ojo con rig) y su base en el modelo
        Dpiezas = []
        nv_total = 0
        for tipo_b in ("piel", "oral", "eyeline", "pestanas", "oclusion"):
            if tipo_b not in mat_local:
                continue
            for nombre, Q, U, J, tipo in todas:
                if tipo != tipo_b:
                    continue
                if nombre in W_morph and nombre in piece_base:
                    Wp, actp = W_morph[nombre]
                    if len(Wp) != len(Q):
                        raise SystemExit("pesos/malla desalineados en %s (%d != %d)" % (
                            nombre, len(Wp), len(Q)))
                    Drt = (Wp * actp[:, None]) @ Tmat.reshape(nb, -1)
                    Drt = Drt.reshape(len(Wp), 15, 3)
                    # espacio de cara (x delante, y abajo, z lateral) -> cuerpo:
                    # x_rt=-Bz*16, y_rt=(bind_y-By)*16, z_rt=Bx*16
                    Dbody = np.stack([Drt[:, :, 2] / 16.0, -Drt[:, :, 1] / 16.0,
                                      -Drt[:, :, 0] / 16.0], axis=2)
                    if abs(pitch) > 1e-9:
                        # los deltas de los gestos giran con la cabeza (sin trasladarlos)
                        Dx = Dbody[:, :, 0].copy()
                        Dy = Dbody[:, :, 1] * cp - Dbody[:, :, 2] * sp
                        Dz = Dbody[:, :, 1] * sp + Dbody[:, :, 2] * cp
                        Dbody = np.stack([Dx, Dy, Dz], axis=2)
                    Dpiezas.append((int(piece_base[nombre]), Dbody))
                    nv_total += len(Wp)
        chans = []
        for g in range(15):
            vi, dv = [], []
            for base_v, D in Dpiezas:
                Dg = D[:, g, :]
                nz = np.where(np.abs(Dg).sum(1) > 1e-5)[0]
                for k in nz:
                    vi.append(base_v + int(k))
                    dv.extend(float(x) for x in Dg[k])
            if vi:
                chans.append(dict(name="gesture_%d" % g, count=len(vi),
                                  flags=P6M.MORPH_POS, weight=0.0, vidx=vi, dv=dv))
        return chans, nv_total

    nmat0 = len(body.get("materials", [])) if body is not None else 0
    nodos = {"piel": 0x9001, "oral": 0x9006, "ojos": 0x9007, "pelo": 0x9002,
             "pestanas": 0x9003, "eyeline": 0x9004, "oclusion": 0x9005}
    bloques = []
    for tipo, node in nodos.items():
        if tipo not in mat_local:
            continue
        b = bloque(tipo)
        if b is not None:
            bloques.append((b, nmat0 + mat_local[tipo], node))

    # base de cada pieza en el modelo final: mismo orden que costruye `bloques` (nodos) y
    # dentro de cada tipo el orden de `todas`; los morphs usan indices de vertice absolutos.
    piece_base = {}
    pos_v = len(body["vertices"]) if body is not None else 0
    for tipo, node in nodos.items():
        if tipo not in mat_local:
            continue
        for nombre, Q, U, J, t in todas:
            if t != tipo:
                continue
            piece_base[nombre] = pos_v
            pos_v += len(Q)
    chans_morph, nv_piel = canales_morph(piece_base)

    if body is not None:
        model = body
        if not a.sin_cuello and corte_curva is None and a.corte_y is None:
            # modo sin corte: la pieza 0 (cuello/pecho completo) sustituye a la del cuerpo PS2
            # (nodo 0x65 cat 0 con material default de la plantilla). Con corte se conserva
            # el cuello del cuerpo PS2. No tocar secciones 0x65/0 de cuerpos convertidos con
            # otros materiales (p. ej. cuerpo PES 2021).
            bm = model.get("materials", [])
            def _es_cuello_plantilla(s):
                if int(s.get("node", -1)) != 0x65 or int(s.get("cat", 0)) != 0:
                    return False
                mi = int(s.get("mat", 0))
                if not (0 <= mi < len(bm)):
                    return False
                return str(bm[mi].get("name", "default")) == "default"
            secs_antes = len(model.get("sections", []))
            model["sections"] = [s for s in model.get("sections", [])
                                 if not _es_cuello_plantilla(s)]
            if len(model["sections"]) != secs_antes:
                print("cuerpo: pieza de cuello/pecho PS2 (0x65 cat 0) sustituida por la de PES 2021")
        idx = [int(x) for x in model["indices"]]
        for (Q, U, Ib, Nb), mat, node in bloques:
            base = len(model["vertices"])
            for k in range(len(Q)):
                model["vertices"].append((tuple(Q[k]), tuple(Nb[k]), tuple(U[k]),
                                          (255, 255, 255, 255),
                                          (bone_idx, 0, 0, 0), (128, 0, 0, 0)))
            first = len(idx)
            idx.extend(int(x) + base for x in Ib.ravel())
            model["sections"].append(P6M.section_default(node=node, cat=0, mat=mat,
                                                         first_index=first,
                                                         index_count=int(Ib.size)))
        model["indices"] = idx
        model["materials"] = list(model.get("materials", [])) + mats
        model["textures"] = list(model.get("textures", [])) + textures
        model["profile"] = P6M.PROFILE_FULL
        model["source"] = os.path.basename(a.salida)
    else:
        idx, sections = [], []
        vlist, ulist, nlist = [], [], []
        first = basev = 0
        for (Q, U, Ib, Nb), mat, node in bloques:
            vlist.append(Q); ulist.append(U); nlist.append(Nb)
            idx.extend(int(x) + basev for x in Ib.ravel())
            sections.append(P6M.section_default(node=node, cat=0, mat=mat,
                                                first_index=first, index_count=int(Ib.size)))
            first += int(Ib.size)
            basev += len(Q)
        vcat, ucat, ncat = np.vstack(vlist), np.vstack(ulist), np.vstack(nlist)
        verts = [(tuple(vcat[i]), tuple(ncat[i]), tuple(ucat[i]), (255, 255, 255, 255),
                  (0, 0, 0, 0), (0, 0, 0, 0)) for i in range(len(vcat))]
        model = dict(vertices=verts, indices=idx, sections=sections,
                     materials=mats, textures=textures,
                     profile=P6M.PROFILE_FULL if len(sections) > 1 else P6M.PROFILE_SIMPLE,
                     source=os.path.basename(a.salida))

    if chans_morph:
        model["morphs"] = list(model.get("morphs", [])) + chans_morph
    blob = P6M.write_p6m(a.salida, model)
    if chans_morph:
        print("morphs: %d gestos (boca/ojos/cejas) desde el rig del FMDL, %d v de piel" % (
            len(chans_morph), nv_piel))
    print("%s: %d vertices, %d triangulos, %d secciones, %d material(es), %d textura(s), %d B" % (
        a.salida, len(model["vertices"]), len(model["indices"]) // 3, len(model["sections"]),
        len(model["materials"]), len(model["textures"]), len(blob)))
    print("  ajuste: sy %.6f (alinea PSP %.4f)  down %.1f  sxz %.3f  offset (%.3f, %.3f, %.3f)  corte: %s  hueso: %s" % (
        sy, s_alinea, down, sxz, ox, oy, oz,
        ("y=%.1f" % a.corte_y) if a.corte_y is not None else ("curva Nico" if corte_curva is not None else "no (pieza completa)"),
        a.hueso if body is not None else "-"))


if __name__ == "__main__":
    main()
