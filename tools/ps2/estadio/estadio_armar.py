#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Arma una entrada de estadio de la PSP sustituyendo modelos de una plantilla PSP por modelos convertidos de PS2.

Uso: estadio_armar.py PLANTILLA ORIGEN_PS2 SLOTS SALIDA.bin [--paquete] [--texturas|--texturas4] [--podar]
  PLANTILLA   entrada PSP valida (9581..9584) de la que se parte (texturas, bloques 0/1/3/4 y los modelos que no se cambian).
  ORIGEN_PS2  entrada PS2 (9061 + 11k) de la que salen los modelos.
  SLOTS       lista de ranuras del bloque 2 a sustituir: "5,6" (misma ranura en origen y destino) o "5:5,8:9" (destino:origen) o "todas".
              "4@330" subdivide los triangulos de esa ranura hasta un lado de 330 unidades (la GPU de la PSP no recorta triangulos grandes).
  SALIDA.bin  entrada nueva, lista para el plugin (afs/0_text/<indice>.bin con el indice de PLANTILLA).
  --paquete   (hace falta para que el juego lo use) mete la entrada nueva dentro de la entrada 55 de 0_text.afs, que es el paquete de estadios
              que el juego lee al preparar el partido; en SALIDA.bin queda la entrada 55 completa (usar como afs/0_text/55.bin).
  --texturas  ademas convierte (estadio_tex.py) las texturas de 8 bits de PS2 que piden los modelos nuevos y las pone en los bloques 0/1
              de la plantilla (ranura = id - 0x2710 en el bloque 0, id - 0x2724 en el 1), sustituyendo las de la plantilla con ese id.
  --texturas4 igual pero cuantiza a 4 bits/16 colores (formato de 8 320 bytes que usa casi todo el estadio de PSP; la mitad de peso)
  --podar     quita de los bloques 0/1 las texturas que ningun modelo de la entrada nueva pide (para que quepa en el hueco del paquete 55)
Escribe en pantalla las texturas que cada modelo nuevo pide (ids 0x2710...) y si la plantilla las tiene.

Contenedor de una entrada (2026-11-23; ver docs/estadios.md): 0x20 cabecera (+4 = bytes usados), luego {5, 8, offsets[5]} relativos a +0x20;
bloques 0..3 = 0x20 de cabecera (00 06 01 00, comprimido, descomprimido) + zlib, rellenados a 16; el bloque 4 va sin comprimir; la entrada
se rellena a sectores de 2048. Dentro del bloque 2 hay {n, 8, offsets[n]} (0 = ranura vacia) y los modelos van alineados a 16.
"""
import os, struct, sys, zlib
AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI)
import estadio_vif as ev  # noqa: E402
import estadio_gpu as eg  # noqa: E402
import estadio_tex as et  # noqa: E402
import pes6_ps2model as pv  # noqa: E402

PUBLICO = set()     # ranuras de destino que llevan publico
# ids de textura del publico de PS2 que la PSP no trae -> la PSP mas parecida (0x2779/0x277a: variantes de camiseta; 0x27d9/0x27da: variantes de la 0x27d8)
ID_PUBLICO = {0x2776: 0x2774, 0x2777: 0x2775, 0x2779: 0x2778, 0x277a: 0x2778, 0x27d9: 0x27d8, 0x27da: 0x27d8}
DATOS = os.environ.get('PES6_DATOS', '/projects/sandbox/data')


FIEL_8BITS = {0x2718} if os.environ.get('PES6_CIELO') == '8' else set()   # por defecto TODAS las texturas (cielo incluido) van a 4 bits y menor resolucion: version fiel pero adaptada a la PSP (PES6_CIELO=8 solo para pruebas) texturas que no se reducen a 4 bits (cielo 256x128)
SIN_TEX = {int(x, 0) for x in os.environ.get('PES6_SIN_TEX', '').split(',') if x}


def leer_entrada(d, k):
    s, n = struct.unpack_from('<II', d, 8 * k)
    return d[s * 2048:(s + n) * 2048]


def partir(e):
    """Devuelve la lista de 5 bloques: (cabecera de 0x20, datos descomprimidos) y el bloque 4 crudo."""
    c = e[0x20:]
    offs = list(struct.unpack_from('<5I', c, 8))
    bl = []
    for i in range(5):
        fin = offs[i + 1] if i < 4 else struct.unpack_from('<I', e, 4)[0] - 0x20
        b = c[offs[i]:fin]
        if i < 4:
            comp, dec = struct.unpack_from('<II', b, 4)
            bl.append((b[:0x20], zlib.decompress(b[0x20:0x20 + comp])))
        else:
            bl.append((None, b))
    return bl


def sub_partir(x):
    n = struct.unpack_from('<I', x, 0)[0]
    offs = list(struct.unpack_from('<%dI' % n, x, 8))
    out = []
    for o in offs:
        if not o:
            out.append(None)
        else:
            out.append(x[o:min([q for q in offs if q > o] + [len(x)])])
    return out


def sub_juntar(trozos, alin=0x10):
    n = len(trozos)
    p = (8 + 4 * n + alin - 1) // alin * alin
    offs, cuerpo = [], b''
    for t in trozos:
        if t is None:
            offs.append(0)
            continue
        offs.append(p + len(cuerpo))
        cuerpo += t + b'\0' * (-len(t) % alin)
    return struct.pack('<II%dI' % n, n, 8, *offs) + b'\0' * (p - 8 - 4 * n) + cuerpo


def juntar(bl):
    cuerpos = []
    for cab, datos in bl[:4]:
        z = zlib.compress(datos, 9)
        h = bytearray(cab)
        struct.pack_into('<II', h, 4, len(z), len(datos))
        b = bytes(h) + z
        cuerpos.append(b + b'\0' * (-len(b) % 16))
    cuerpos.append(bl[4][1])
    offs, p = [], 0x20     # los offsets cuentan desde +0x20 de la entrada; el primer bloque va tras la tabla de 0x20 bytes
    for b in cuerpos:
        offs.append(p)
        p += len(b)
    c = struct.pack('<II5I', 5, 8, *offs)
    c += b'\0' * (0x20 - len(c))
    cuerpo = c + b''.join(cuerpos)
    usado = 0x20 + len(cuerpo)
    cab = bytearray(0x20)
    cab[1] = 6
    struct.pack_into('<I', cab, 4, usado)
    e = bytes(cab) + cuerpo
    return e + b'\0' * (-len(e) % 2048)


def paquete55(d, k, nueva):
    """Entrada 55 de 0_text.afs = {n=7, suma de tamanos, ids[7] (0x10000|entrada), tamanos[7]} + 7 entradas seguidas desde +0x40
    (9581-9584, 9024, 9025, 9051: copias exactas de las entradas sueltas). Devuelve la 55 con la entrada k sustituida por 'nueva',
    recortada a los bytes usados y rellenada al tamano original: el paquete no cambia de tamano ni de cabecera.
    El paquete NO puede crecer: comprobado en el juego (2026-11-23) que con un paquete mayor lo descarta y lee el estadio suelto del
    disco; el plugin (alfa.11) tambien rechaza un 55.bin mayor que el original."""
    b = bytearray(leer_entrada(d, 55))
    n = struct.unpack_from('<I', b, 0)[0]
    ids = struct.unpack_from('<%dI' % n, b, 8)
    tam = list(struct.unpack_from('<%dI' % n, b, 8 + 4 * n))
    p = 0x40
    for i, t in zip(ids, tam):
        if (i & 0xFFFF) == k:
            usado = struct.unpack_from('<I', nueva, 4)[0]
            if usado > t:
                raise SystemExit('la entrada nueva ocupa %d bytes y en el paquete caben %d (el paquete no puede crecer: usar --texturas4, '
                                 '--podar o subdividir menos)' % (usado, t))
            b[p:p + t] = nueva[:usado] + b'\0' * (t - usado)
            return bytes(b)
        p += t
    raise SystemExit('la entrada %d no esta en el paquete 55' % k)


def ids_textura(m):
    """Ids de textura (0x2710...) del modelo: cabecera +0x38 = cuantas, +0x3C = donde esta la lista (comprobado en PS2 y PSP, 2026-11-23;
    antes se leia todo lo que hay tras las matrices y salian ids falsas sacadas de los vertices)."""
    n, p = struct.unpack_from('<II', m, 0x38)
    if not (0 < n < 256 and 0x80 <= p and p + 4 * n <= len(m)):
        return []
    return list(struct.unpack_from('<%dI' % n, m, p))


def ids_entrada(bl):
    out = set()
    for i in (0, 1):
        for t in sub_partir(bl[i][1]):
            if t:
                out.add(struct.unpack_from('<I', t, 0x0C)[0])
    return out


def remapear_ids(m, conservar, remap, tb, ps2, pedidas):
    """Cambia en la lista de texturas del modelo convertido las ids que la plantilla necesita conservar por ids libres del bloque 1
    (0x2724 + ranura vacia). La misma id PS2 recibe siempre la misma id nueva."""
    n, p = struct.unpack_from('<II', m, 0x38)
    if not (0 < n < 256 and 0x80 <= p and p + 4 * n <= len(m)):
        return m
    m = bytearray(m)
    for k in range(n):
        i = struct.unpack_from('<I', m, p + 4 * k)[0]
        if i not in conservar or i not in ps2:
            continue
        if i not in remap:
            libres = [r for r, t in enumerate(tb[1]) if t is None and 0x2724 + r not in conservar and 0x2724 + r not in pedidas
                      and 0x2724 + r not in remap.values()]
            if not libres:
                sys.exit('no quedan ranuras libres en el bloque 1 para mover la textura %#x' % i)
            remap[i] = 0x2724 + libres[0]
            ps2[remap[i]] = ps2[i]
        struct.pack_into('<I', m, p + 4 * k, remap[i])
    return bytes(m)


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        return
    kp, ko, spec, salida = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4]
    d = open(os.path.join(DATOS, '0_text.afs'), 'rb').read()
    bl = partir(leer_entrada(d, kp))
    if os.environ.get('PES6_PS2_TEXT'):    # origen en el 0_text.afs de PS2 (release Ps2): ORIGEN_PS2 es la entrada del modelo (G + 8 del grupo de la tabla 0x398F00)
        import pes6_afs
        with open(os.environ['PES6_PS2_TEXT'], 'rb') as fp:
            _, toc = pes6_afs.read_toc(fp)
            fp.seek(toc[ko][0]); origen = fp.read(toc[ko][1])
    else:
        origen = leer_entrada(d, ko)
    bo = partir(origen)
    mp, mo = sub_partir(bl[2][1]), sub_partir(bo[2][1])
    if spec == 'todas':
        pares = [(j, j) for j in range(len(mp)) if mo[j]]
        lados = {}
    else:
        pares, lados = [], {}
        for t in spec.split(','):
            t, _, lado = t.partition('@')       # "4@330": ranura 4 subdividida con lado maximo 330 (estadio_gpu.convertir_trozo_sub)
            dst, org = (int(v) for v in (t.split(':') if ':' in t else (t, t)))
            pares.append((dst, org))
            if lado:
                lados[dst] = float(lado)
    if '--publico' in sys.argv:
        # --publico [NIVEL | E,O,S,N]: el PUBLICO de PS2 (4 niveles de asistencia 0-3, por defecto 3 = lleno) pasa a las ranuras 14-17 de la PSP, que son los
        # 4 LADOS de la grada (este x>0, oeste x<0, sur z>0, norte z<0; la PSP trae un solo nivel). En PS2 el lado este (aficion visitante) es el unico
        # modelo de la entrada ko-8+NIVEL y los otros tres (local) son los 3 modelos de la entrada ko-4+NIVEL (oeste, sur, norte). Las texturas del
        # publico (0x2774..., 0x27d8) no estan en la entrada: el motor las resuelve; las ids PS2 que la PSP no usa se cambian por ID_PUBLICO.
        import pes6_afs
        a = sys.argv[sys.argv.index('--publico') + 1:]
        niv = [int(v) for v in a[0].split(',')] if a and a[0][0].isdigit() else [3]
        niv = niv * 4 if len(niv) == 1 else niv      # un nivel por lado: este, oeste, sur, norte (el presupuesto de memoria del juego no deja el nivel 3 en los cuatro)

        def _modelos(k):
            fp.seek(toc[k][0]); e = fp.read(toc[k][1])
            r = zlib.decompressobj().decompress(e[0x20:])
            n = struct.unpack_from('<I', r, 0)[0]
            return [r[o:] for o in struct.unpack_from('<%dI' % n, r, 8)]
        with open(os.environ['PES6_PS2_TEXT'], 'rb') as fp:
            _, toc = pes6_afs.read_toc(fp)
            lados_ps2 = [_modelos(ko - 8 + niv[0])[0]] + [_modelos(ko - 4 + niv[i])[i - 1] for i in (1, 2, 3)]
        for i, mdl in enumerate(lados_ps2):
            mo.append(mdl)
            pares.append((14 + i, len(mo) - 1))
            PUBLICO.add(14 + i)
    if '--vallas' in sys.argv:
        # --vallas: las vallas publicitarias. En la PSP van dentro del paquete (ranura 21 = 68 trozos con las ids 0x283c-0x286a, ranura 7 = carteles 0x271b);
        # en PS2 son la entrada ko+2 del grupo (ko = modelo, ranura 8; ko+2 = ranura 10): contenedor {2} -> trozo 0 = contenedor de 3 modelos zlib (0 = vallas, 1 = carteles).
        # (2026-11-24: comprobado que la entrada del grupo de PS2 tiene los mismos modelos que las ranuras 21 y 7 de la PSP: ids y cajas)
        import pes6_afs
        with open(os.environ['PES6_PS2_TEXT'], 'rb') as fp:
            _, toc = pes6_afs.read_toc(fp)
            fp.seek(toc[ko + 2][0]); e = fp.read(toc[ko + 2][1])
        c = e[0x20:]
        o0 = struct.unpack_from('<I', c, 8)[0]
        b = c[o0 + 0x20:]
        q = struct.unpack_from('<I', b, 8)[0]
        comp = struct.unpack_from('<I', b, q + 4)[0]
        r = zlib.decompress(b[q + 0x20:q + 0x20 + comp])
        n = struct.unpack_from('<I', r, 0)[0]
        offs = [o for o in struct.unpack_from('<%dI' % n, r, 8) if o]
        for dst, o in zip((21, 7), offs):
            mo.append(r[o:])
            pares.append((dst, len(mo) - 1))
    if '--omitir' in sys.argv:
        eg.OMITIR_IDS = {int(v, 0) for v in sys.argv[sys.argv.index('--omitir') + 1].split(',')}
    tiene = ids_entrada(bl)
    # --quitar 14,15,16,17: ranuras de la plantilla PSP que se vacian (gradas de PSP que se solapan con las de PS2; 2026-11-24)
    quitar = {int(v) for v in sys.argv[sys.argv.index('--quitar') + 1].split(',')} if '--quitar' in sys.argv else set()
    usadas_original = set()
    for m in mp:
        if m:
            usadas_original |= set(ids_textura(m))
    for q in quitar:
        mp[q] = None
    base = eg._cabecera_base()
    texturas = '--texturas' in sys.argv or '--texturas4' in sys.argv
    conv = et.convertir_cualquiera4 if '--texturas4' in sys.argv else et.convertir
    if texturas:
        ps2 = {}   # id -> textura PS2
        for b in (0, 1):
            for t in sub_partir(bo[b][1]):
                if t:
                    ps2[struct.unpack_from('<I', t, 0x0C)[0]] = t
        tb = [sub_partir(bl[0][1]), sub_partir(bl[1][1])]
        puestas, sin = [], []
    # Texturas de la plantilla que siguen haciendo falta (2026-11-24): las de los modelos PSP que no se sustituyen y las que no pide
    # ningun modelo de la entrada (las usan otros modelos del juego: 0x274f = red de la porteria, 0x2750 = banderin de corner).
    # Una textura PS2 con la misma id que una de esas va a otra id libre del bloque 1 y se cambia en la lista del modelo convertido;
    # antes se sobrescribian y la red, los banderines y las ranuras 14-17 de la PSP salian con imagenes de PS2.
    destinos = {dst for dst, _ in pares}
    usadas_plantilla, conservar = usadas_original, set()
    for j, m in enumerate(mp):
        if m:
            if j not in destinos:
                conservar |= set(ids_textura(m))
    conservar |= tiene - usadas_plantilla
    remap = {}
    pedidas = set()   # ids que piden los modelos PS2 que se van a convertir (no se pueden usar como destino)
    for _, org in pares:
        if mo[org]:
            pedidas |= set(ids_textura(mo[org]))
    for dst, org in pares:
        if mo[org] is None:
            print('ranura %d: el origen no tiene modelo, se omite' % org)
            continue
        eg.DOBLE = dst in {int(v) for v in os.environ.get('PES6_DOBLE', '').split(',') if v}
        nuevo, st = eg.convertir_modelo(mo[org], base, lados.get(dst), (eg.color_dominante(mp[dst]) if mp[dst] and dst in (4, 5) else None) or 0xFFFFFFFF, dst in (4, 5), dst in (1, 6))   # color de la plantilla y giro unico solo en campo y capa del corte (comprobado en la PSP)
        if os.environ.get('PES6_W64', '0x60'):   # palabra +0x64 de la cabecera del modelo (0x60 en todos los modelos PSP originales)
            nuevo = bytearray(nuevo); struct.pack_into('<I', nuevo, 0x64, int(os.environ.get('PES6_W64', '0x60'), 0)); nuevo = bytes(nuevo)
        if dst in PUBLICO:
            nuevo = bytearray(nuevo); n_i, p_i = struct.unpack_from('<II', nuevo, 0x38)
            for k in range(n_i):
                v = struct.unpack_from('<I', nuevo, p_i + 4 * k)[0]
                if v in ID_PUBLICO:
                    struct.pack_into('<I', nuevo, p_i + 4 * k, ID_PUBLICO[v])
            nuevo = bytes(nuevo)
        elif texturas:
            nuevo = remapear_ids(nuevo, conservar, remap, tb, ps2, pedidas)
        ids = ids_textura(nuevo)
        print('ranura %2d <- %2d: %6d bytes (antes %s)  texturas %s  faltan en plantilla: %s' %
              (dst, org, len(nuevo), len(mp[dst]) if mp[dst] else None, [hex(i) for i in ids],
               [hex(i) for i in ids if i not in tiene] or '-'))
        mp[dst] = nuevo
        if texturas:
            for i in ids:
                t = ps2.get(i)
                c = (et.convertir(t) if i in FIEL_8BITS else conv(t)) if t and i not in SIN_TEX else None   # el cielo se conserva a 8 bits y a su tamano (la cuantizacion a 4 bits lo posteriza)   # PES6_SIN_TEX=0x2710,... deja esas texturas como estan en la plantilla (para bisecar)
                if c is None:
                    sin.append(i)
                    continue
                b, ranura = (0, i - 0x2710) if i < 0x2724 else (1, i - 0x2724)
                if ranura >= len(tb[b]):
                    sin.append(i)
                    continue
                c = bytearray(c); struct.pack_into('<I', c, 0x0C, i); c = bytes(c)
                tb[b][ranura] = c
                puestas.append(i)
    if texturas:
        print('texturas PS2 convertidas y puestas: %s' % [hex(i) for i in sorted(set(puestas))])
        print('texturas sin poner (no son de 8 bits o no existen en PS2): %s' % [hex(i) for i in sorted(set(sin))])
        if remap:
            print('ids PS2 movidas para no pisar texturas de la plantilla: %s' % ', '.join('%#x->%#x' % kv for kv in sorted(remap.items())))
        if '--podar' in sys.argv:
            quedan = set()
            for j, m in enumerate(mp):
                if m:
                    quedan |= set(ids_textura(m))
            quitadas = 0
            for b in (0, 1):
                for r, t in enumerate(tb[b]):
                    i = struct.unpack_from('<I', t, 0x0C)[0] if t else 0
                    if t and 0x2710 <= i < 0x2764 and i not in quedan and i not in conservar:   # las especiales (0x27d8, 0x2af8...) y las que usan otros modelos se conservan
                        tb[b][r] = None
                        quitadas += 1
            print('podadas %d texturas que ningun modelo de la entrada pide' % quitadas)
        bl[0] = (bl[0][0], sub_juntar(tb[0]))
        bl[1] = (bl[1][0], sub_juntar(tb[1]))
    bl[2] = (bl[2][0], sub_juntar(mp))
    e = juntar(bl)
    if '--paquete' in sys.argv:
        e = paquete55(d, kp, e)
        print('paquete 55: entrada %d sustituida (%d bytes en total)' % (kp, len(e)))
    open(salida, 'wb').write(e)
    # comprobacion: releer
    if '--paquete' not in sys.argv:
        b2 = partir(e)
    if '--paquete' not in sys.argv and not texturas:
        assert [len(x[1]) for x in b2] == [len(x[1]) for x in bl], 'tamanos distintos al releer'
    print('escrito %s: %d bytes (%d sectores)' % (salida, len(e), len(e) // 2048))


if __name__ == '__main__':
    main()
