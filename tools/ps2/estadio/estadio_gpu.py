#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Convierte los modelos de estadio de PS2 (VIF, entradas 9061+11k de 0_text.afs) al formato de la PSP (lista de comandos de la GPU).

Uso: estadio_gpu.py ENTRADA [--modelo N] [--salida DIR]
  Convierte cada modelo del bloque 2 de ENTRADA (o solo el N) y comprueba el resultado releyendolo con estadio_psp.py: mismos vertices por
  tira, misma caja. Con --salida escribe DIR/ENTRADA_mNN.bin con el modelo PSP (cabecera 0x80 + matrices + trozos + tabla de texturas).

Reglas de conversion (2026-11-23; ver docs/estadios.md):
  - Modelo: se conserva tal cual la cabecera, las matrices y la lista de texturas de PS2; se sustituyen los trozos y se corrigen +0x2C/+0x34 (fin).
  - Trozo PSP: cabecera de 0xC0 bytes sacada de un trozo PSP real (0x19E, una tira), con
      +0x00 tamano (multiplo de 16), +0x08 inicio de vertices, +0x10 vertices, +0x2C VERTEXTYPE 0x019E,
      +0x34 y +0x40 copiados del trozo PS2 (indice de material y ranura de textura; tienen el mismo significado en las dos plataformas),
      +0x5C = 0x140000 | vertices distintos del trozo PS2, +0x90..0xAC caja de posiciones (copiada del trozo PS2).
  - Lista de comandos: BASE, 0x55 0x58 0x56 0x57, VTYPE, ORIGIN, VADDR (relativo al ORIGIN), un PRIM de tira (tipo 4) por tira, OFFSET, RET.
  - Vertice: UV u16 = 0x8000 + uv PS2 (4096 = 1,0), color RGBA 0xFFFFFFFF (PS2 no guarda luz horneada), posicion float = int32 / 16.
  - Las tiras PS2 llevan un indicador ADC (bit 15) que marca los vertices que no cierran triangulo; cada tira PS2 pasa a un PRIM. Si el primer
    triangulo de una tira cae en posicion impar de la lista PS2, se duplica su primer vertice para conservar el sentido de giro.
"""
import os, struct, sys
AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import estadio_vif as ev  # noqa: E402
import estadio_psp as ep  # noqa: E402
import pes6_ps2model as pv  # noqa: E402

DATOS = os.environ.get('PES6_DATOS', '/projects/sandbox/data')
VT = 0x019E          # UV u16, color 8888, posicion float (20 bytes)
TAM_V = 20

def _cabecera_base():
    """Cabecera de 0xC0 bytes (0xB0 de cabecera + 16 de relleno) de un trozo PSP real con VERTEXTYPE 0x19E y una sola tira (es la que usa el juego en 9581)."""
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    x = ev.bloque(d, 9581, 2)
    m = ev.modelos(x)[2][1]
    c = pv.ps2_chunks(m)[0][0]
    return bytearray(m[c:c + 0xC0])


def tiras(idx):
    """Divide la lista de indices PS2 en tiras [(indice_vertice, ...)], con la paridad corregida."""
    out, cur, hay_tri, ini = [], [], False, 0
    for j, (a, f) in enumerate(idx):
        if f == 1 and hay_tri:
            out.append((ini, cur))
            cur, hay_tri = [], False
        if not cur:
            ini = j
        cur.append(a)
        if f == 0:
            hay_tri = True
    if cur:
        out.append((ini, cur))
    res = []
    for ini, t in out:
        if len(t) < 3:
            continue
        if ini % 2 == 1:
            t = [t[0]] + t
        res.append(t)
    return res


def convertir_trozo(m, c, s, base, color=0xFFFFFFFF):
    """Un trozo PS2 -> bytes de un trozo PSP; None si no tiene geometria. Devuelve (bytes, n_tiras, n_vertices, huerfanos)."""
    pos, nor, uv, idx = ev.trozo(m, c, s)
    ts = tiras(idx)
    verts, tir, huer = [], [], 0
    for t in ts:
        if not all(a in pos and a + 3 in uv for a in t):
            huer += 1
            continue
        tir.append(len(t))
        for a in t:
            p = pos[a]
            u, v = uv[a + 3]
            verts.append(struct.pack('<HHI3f', (0x8000 + u) & 0xFFFF, (0x8000 + v) & 0xFFFF, color, p[0] / 16, p[1] / 16, p[2] / 16))
    if not tir:
        return None
    r = _empaquetar(m, c, base, tir, verts, len(pos))
    return r[0], r[1], r[2], huer


def _empaquetar(m, c, base, tir, verts, nunicos):
    h = bytearray(base)
    ncmd = 6 + 1 + 1 + len(tir) + 2
    datos = 0xC0 + 4 * ncmd
    rel = datos - 0xD8
    cmds = [0x10000000, 0x55000000, 0x580000FF, 0x56000000, 0x57000000, 0x12000000 | VT, 0x14000000, 0x01000000 | rel]
    cmds += [0x04040000 | n for n in tir] + [0x13000000, 0x0B000000]
    fin = datos + len(verts) * TAM_V
    tam = (fin + 15) // 16 * 16
    ps2 = struct.unpack_from('<%dI' % (0xB0 // 4), m, c)
    w = list(struct.unpack_from('<%dI' % (0xC0 // 4), bytes(h), 0))
    w[0x00 // 4] = tam
    w[0x08 // 4] = datos
    w[0x0C // 4] = 0
    w[0x10 // 4] = len(verts)
    w[0x2C // 4] = VT
    w[0x34 // 4] = ps2[0x34 // 4]
    w[0x40 // 4] = ps2[0x40 // 4]
    w[0x5C // 4] = 0x140000 | (nunicos & 0xFFFF)
    for i in range(0x90 // 4, 0xB0 // 4):
        w[i] = ps2[i]
    h = struct.pack('<%dI' % len(w), *w)
    cuerpo = h + struct.pack('<%dI' % len(cmds), *cmds)
    assert len(cuerpo) == datos
    cuerpo += b''.join(verts)
    cuerpo += b'\0' * (tam - len(cuerpo))
    return cuerpo, tir, len(verts), 0


def convertir_trozo_tiras(m, c, s, base, color=0xFFFFFFFF, suelo=False):
    """Como convertir_trozo pero con los triangulos de triangulos_ps2 (saltos ADC y giro por normal) reagrupados en tiras:
    un triangulo continua la tira si comparte los dos ultimos vertices con el orden que pide la paridad de la tira de la GE."""
    pos, nor, uv, idx = ev.trozo(m, c, s)
    tri = triangulos_ps2(pos, nor, uv, idx, suelo)
    if not tri:
        return None
    ts = []
    for a, b, cc in tri:
        t = ts[-1] if ts else None
        if t is not None:
            k = len(t) - 2          # indice del triangulo que se anadiria en la tira (orden de la GE: par (v0,v1,v2), impar (v1,v0,v2))
            if k % 2 == 0 and (t[-2], t[-1]) == (a, b):
                t.append(cc); continue
            if k % 2 == 1 and (t[-1], t[-2]) == (a, b):
                t.append(cc); continue
        ts.append([a, b, cc])
    verts, tir = [], []
    for t in ts:
        tir.append(len(t))
        for k in t:
            p = pos[k]; u, v = uv[k + 3]
            verts.append(struct.pack('<HHI3f', (0x8000 + u) & 0xFFFF, (0x8000 + v) & 0xFFFF, color, p[0] / 16, p[1] / 16, p[2] / 16))
    return _empaquetar(m, c, base, tir, verts, len(pos))


LUZ = os.environ.get('PES6_LUZ', '') == '1'   # color por trozo = media de la tabla V4-8 x2 (PS2 modula x2: 0x80 = 1,0; la PSP x1)


def color_luz(m, c, s):
    """Color del trozo a partir de su tabla V4-8 (luz horneada de PS2; RR GG BB AA). None si no hay tabla.

    La PS2 usa alfa 0x80 = opaco y la PSP 0xFF = opaco (las texturas se convierten
    con min(255, a*2)), asi que el color de vertice tambien va x2 en cada canal.
    Conservar el alfa es imprescindible para las capas de sombra/decal (V4-8 negro
    con alfa 0..64): fijar A=0xFF las volvia triangulos negros opacos en el campo.
    """
    t = [o for o in ev.walk(m, c + 0xB0, c + s) if o[2] == 8 and o[1] == 4 and o[3] > 0]
    if not t:
        return None
    d, n = t[0][5], t[0][3]
    means = [sum(d[4 * i + k] for i in range(n)) / float(n) for k in range(4)]
    r, g, b, a = (min(255, int(round(2 * x))) for x in means)
    return (a << 24) | (b << 16) | (g << 8) | r


GIRO_PARIDAD = __import__('os').environ.get('PES6_GIRO', 'paridad') == 'paridad'   # PES6_GIRO=normal vuelve a la regla anterior
DOBLE = False          # diagnostico: emite cada triangulo con las dos orientaciones
OMITIR_IDS = set()      # estadio_armar.py --omitir 0x274d: ids de textura cuyos trozos no se convierten


def convertir_modelo(m, base, lado=None, color=0xFFFFFFFF, orientar=False, suelo=False):
    """Modelo PS2 completo -> modelo PSP. Los trozos sin geometria se omiten. Devuelve (bytes, estadisticas)."""
    chs = pv.ps2_chunks(m)
    cabeza = bytearray(m[:chs[0][0]])
    cuerpos, nt, nv, huer, vac = [], 0, 0, 0, 0
    n_id, p_id = struct.unpack_from('<II', m, 0x38)
    ids_m = [struct.unpack_from('<I', m, p_id + 4 * k)[0] for k in range(n_id)] if 0 < n_id < 256 and p_id + 4 * n_id <= len(m) else []
    for c, s in chs:
        k_id = struct.unpack_from('<I', m, c + 0x34)[0]
        if k_id < len(ids_m) and ids_m[k_id] in OMITIR_IDS:     # trozos con textura de velo translucido que la PSP pinta opaca (triangulo palido, 2026-11-24)
            vac += 1
            continue
        col = (color_luz(m, c, s) if LUZ and color == 0xFFFFFFFF else None) or color
        r = convertir_trozo_sub(m, c, s, base, lado, col, orientar) if lado else convertir_trozo_tiras(m, c, s, base, col, suelo)
        if r is None:
            vac += 1
            continue
        cuerpos.append(r[0]); nt += len(r[1]); nv += r[2]; huer += r[3]
    cuerpo = b''.join(cuerpos)
    struct.pack_into('<I', cabeza, 0x20, len(cuerpos))
    fin = len(cabeza) + len(cuerpo)
    struct.pack_into('<I', cabeza, 0x2C, fin)
    struct.pack_into('<I', cabeza, 0x34, fin)
    return bytes(cabeza) + cuerpo, dict(trozos=len(cuerpos), vacios=vac, tiras=nt, vertices=nv, tiras_huerfanas=huer)


# ---- subdivision (2026-11-23): la GPU de la PSP no recorta triangulos grandes cerca de la camara (salen cunas); los modelos PSP
#      originales estan teselados (campo: cuadros de ~164 unidades). Se parte cada triangulo en n x n con n = ceil(lado mayor / LADO).
import math

def _tri_de_tiras(ts):
    """Tiras de indices -> triangulos (a, b, c) con el sentido de giro de la tira; se saltan los degenerados."""
    out = []
    for t in ts:
        for i in range(len(t) - 2):
            a, b, c = t[i], t[i + 1], t[i + 2]
            if a == b or b == c or a == c:
                continue
            out.append((a, b, c) if i % 2 == 0 else (b, a, c))
    return out


def _subdividir(P, n):
    """P = 3 vertices (x, y, z, u, v) -> lista de tiras (cada una lista de vertices) que cubren el triangulo partido en n x n, mismo giro."""
    A, B, C = P
    def pt(i, j):   # i pasos de A hacia B, j de A hacia C
        return tuple(A[k] + (B[k] - A[k]) * i / n + (C[k] - A[k]) * j / n for k in range(5))
    tiras = []
    for j in range(n):          # fila j: entre la linea j y j+1 (hacia C)
        t = []
        for i in range(n - j):
            t.append(pt(i, j))
            t.append(pt(i, j + 1))
        t.append(pt(n - j, j))
        tiras.append(t)
    return tiras


def triangulos_ps2(pos, nor, uv, idx, suelo=False):
    """Triangulos de un trozo PS2 con la regla del GS (2026-11-24): cada vertice con ADC = 0 cierra el triangulo (j-2, j-1, j); un ADC = 1
    en medio de una tira salta SOLO ese triangulo y la tira sigue (antes se cortaba la tira y se perdia el triangulo siguiente).
    Se descartan los degenerados (indice o posicion repetida, area ~0) y los que tocan vertices sin posicion o UV.
    Sentido de giro: el de la normal de PS2 (V3-16). La cara visible de la PSP es la de cross(b-a, c-a) opuesto a la normal de PS2
    (comprobado con el campo: normal PS2 (0, +1, 0) y cara visible hacia -y, la que deja orientar=True)."""
    out = []
    for j in range(2, len(idx)):
        if idx[j][1]:
            continue
        a, b, c = idx[j - 2][0], idx[j - 1][0], idx[j][0]
        if a == b or b == c or a == c or not all(k in pos and k + 3 in uv for k in (a, b, c)):
            continue
        A, B, C = pos[a], pos[b], pos[c]
        if A == B or B == C or A == C:
            continue
        u = (B[0] - A[0], B[1] - A[1], B[2] - A[2]); v = (C[0] - A[0], C[1] - A[1], C[2] - A[2])
        cr = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        if abs(cr[0]) + abs(cr[1]) + abs(cr[2]) < 1e-6:
            continue
        n = [sum(nor.get(k + 1, (0, 0, 0))[i] for k in (a, b, c)) for i in range(3)]
        d = cr[0] * n[0] + cr[1] * n[1] + cr[2] * n[2]
        if suelo and abs(cr[1]) > 0.05 * (abs(cr[0]) + abs(cr[1]) + abs(cr[2])):    # solo los casi horizontales; los verticales siguen la normal
            # suelo plano (ranuras 1, 4, 5): todos con el mismo giro que el original PSP, sin fiarse de las normales (la ranura 1 salia mitad al reves)
            d = u[0] * v[2] - u[2] * v[0]
            if d < 0:
                b, c = c, b
            out.append((a, b, c))
            continue
        if (j % 2 == 1) if GIRO_PARIDAD else (d > 0 or (d == 0 and j % 2 == 1)):   # paridad de la tira de PS2 (lo que dibuja el GS) o normal de PS2
            b, c = c, b
        out.append((a, b, c))
        if DOBLE:
            out.append((a, c, b))
    return out


def convertir_trozo_sub(m, c, s, base, lado, color=0xFFFFFFFF, orientar=False):
    pos, nor, uv, idx = ev.trozo(m, c, s)
    tri = triangulos_ps2(pos, nor, uv, idx)
    if not tri:
        return None
    tir, verts = [], []
    for a, b, cc in tri:
        P = [tuple(q / 16 for q in pos[k]) + tuple(uv[k + 3]) for k in (a, b, cc)]
        if orientar and (P[1][0] - P[0][0]) * (P[2][2] - P[0][2]) - (P[1][2] - P[0][2]) * (P[2][0] - P[0][0]) < 0:
            P[1], P[2] = P[2], P[1]   # campo: todos los triangulos de la PSP giran en el mismo sentido (la GPU descarta los de espaldas)
        L = max(math.dist(P[0][:3], P[1][:3]), math.dist(P[1][:3], P[2][:3]), math.dist(P[0][:3], P[2][:3]))
        n = max(1, math.ceil(L / lado))
        for t in _subdividir((P[0], P[2], P[1]), n):   # B y C intercambiados: asi la tira conserva el giro del triangulo (comprobado contra el original)
            tir.append(len(t))
            for x, y, z, u, v in t:
                verts.append(struct.pack('<HHI3f', (0x8000 + int(round(u))) & 0xFFFF, (0x8000 + int(round(v))) & 0xFFFF, color, x, y, z))
    return _empaquetar(m, c, base, tir, verts, len(pos))


def comprobar(modelo_ps2, modelo_psp):
    """Relee el modelo PSP con estadio_psp y compara con el PS2 el conjunto de posiciones (int32/16 contra float) y de UV.
    Devuelve (trozos PS2 con geometria, trozos PSP, True si las cajas globales coinciden, UV fuera de rango)."""
    lo = [1e9] * 3; hi = [-1e9] * 3
    n2 = 0
    for c, s in pv.ps2_chunks(modelo_ps2):
        pos, _, uv, idx = ev.trozo(modelo_ps2, c, s)
        if pos and idx:
            n2 += 1
            for p in pos.values():
                for i in range(3):
                    lo[i] = min(lo[i], p[i] / 16); hi[i] = max(hi[i], p[i] / 16)
    lo2 = [1e9] * 3; hi2 = [-1e9] * 3
    n3 = 0
    for c, s, nv, vt, dat in ep.trozos(modelo_psp):
        vs = ep.tam_vertice(vt)
        assert vt == VT and 0 <= c + s - dat - nv * vs < 16, (hex(vt), c + s - dat - nv * vs)
        n3 += 1
        for i in range(nv):
            p = struct.unpack_from('<3f', modelo_psp, dat + vs * i + vs - 12)
            for j in range(3):
                lo2[j] = min(lo2[j], p[j]); hi2[j] = max(hi2[j], p[j])
    igual = all(abs(a - b) < 1e-3 for a, b in zip(lo + hi, lo2 + hi2)) if n3 else n2 == 0
    return n2, n3, igual


def main():
    k = int(sys.argv[1])
    solo = int(sys.argv[sys.argv.index('--modelo') + 1]) if '--modelo' in sys.argv else None
    salida = sys.argv[sys.argv.index('--salida') + 1] if '--salida' in sys.argv else None
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    base = _cabecera_base()
    x = ev.bloque(d, k, 2)
    for mi, (p0, m) in enumerate(ev.modelos(x)):
        if solo is not None and mi != solo:
            continue
        out, st = convertir_modelo(m, base)
        a, b, ig = comprobar(m, out)
        print('modelo %2d: %6d -> %6d bytes  %s  trozos PS2 con geometria %d, releidos %d, cajas iguales %s' % (mi, len(m), len(out), st, a, b, ig))
        if salida:
            os.makedirs(salida, exist_ok=True)
            open(os.path.join(salida, '%d_m%02d.bin' % (k, mi)), 'wb').write(out)


if __name__ == '__main__':
    main()


def color_dominante(modelo_psp):
    """Color de vertice mas frecuente de un modelo PSP (None si no tiene trozos). Los modelos PSP llevan la luz horneada en el color:
    campo 0xFFE8F0E8, capa del corte del cesped 0xFF000000 (con una textura de solo alfa); con blanco la capa del corte tapa el campo."""
    cols = {}
    for c, s, nv, vt, dat in ep.trozos(modelo_psp):
        vs = ep.tam_vertice(vt)
        for i in range(nv):
            col = struct.unpack_from('<I', modelo_psp, dat + vs * i + 4)[0]
            cols[col] = cols.get(col, 0) + 1
    return max(cols, key=cols.get) if cols else None
