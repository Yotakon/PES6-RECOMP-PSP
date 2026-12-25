#!/usr/bin/env python3
"""Refleja en X los cuerpos P6M de PC (en el juego salian con textos y dorsales en espejo).

    espejo_x.py DIRECTORIO     (en el sitio; una sola vez, despues de fix_huesos.py y add_inner.py)

Posicion y normal: x -> -x. Huesos laterales t1 intercambiados e indices de cada triangulo
invertidos (un reflejo cambia el sentido). UV, pesos y categorias no cambian."""
import glob, os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import p6m_lib as P

SWAP = {}
for a, b in ((2, 3), (4, 5), (7, 8), (9, 10), (12, 13), (14, 15), (17, 18)):
    SWAP[a], SWAP[b] = b, a


def mirror(path):
    m = P.read_p6m_file(path)
    if m['morphs'] or len(m['bones']) != 19:
        raise SystemExit('%s: no es un cuerpo P6M de PC' % path)
    out = []
    for v in m['vertices']:
        v = list(v)
        v[0] = (-v[0][0], v[0][1], v[0][2])
        v[1] = (-v[1][0], v[1][1], v[1][2])
        v[4] = tuple(SWAP.get(j, j) if w else j for j, w in zip(v[4], v[5]))
        out.append(tuple(v))
    m['vertices'] = out
    ix = list(m['indices'])
    for t in range(0, len(ix), 3):
        ix[t + 1], ix[t + 2] = ix[t + 2], ix[t + 1]
    m['indices'] = ix
    open(path, 'wb').write(P.pack_p6m(m))


if __name__ == '__main__':
    files = sorted(glob.glob(os.path.join(sys.argv[1], 'body*.p6m')))
    for f in files:
        mirror(f)
    print('%d cuerpos reflejados' % len(files))
