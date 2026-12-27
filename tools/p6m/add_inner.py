#!/usr/bin/env python3
"""Agrega a los cuerpos P6M (PS2 o PC) las piezas del inner (nodo 0x65, cats 54 y 55; docs/87).

    add_inner.py DIRECTORIO     (modifica en el sitio los body*.p6m con piel de brazo)

54 sustituye la piel 3/31 (brazo) y 55 la 34/35 (muneca) con una copia encima del brazo;
el runtime aplica la textura de arrugas y el corte en la muneca. Lo original queda intacto."""
import glob, os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import p6m_lib as P

ARM = (3, 31, 34, 35)


def add(path):
    m = P.read_p6m_file(path)
    V, I, secs = list(m['vertices']), list(m['indices']), list(m['sections'])
    src = [s for s in secs if s['node'] == 0x65 and s['cat'] in ARM]
    if {s['cat'] for s in src} != set(ARM) or any(s['cat'] in (54, 55) for s in secs):
        return False
    PP = np.array([v[0] for v in V], float)
    for cat, cats in ((54, (3, 31)), (55, (34, 35))):
        first = len(I)
        part = [s for s in src if s['cat'] in cats]
        for s in part:
            ix = I[s['first_index']:s['first_index'] + s['index_count']]
            ids, dup = sorted(set(ix)), {}
            for u in ids:
                x = PP[u][0]
                ring = [k for k in ids if abs(PP[k][0] - x) < 20]
                d = PP[u] - PP[ring].mean(0)
                d[0] = 0
                d /= max(np.linalg.norm(d), 1e-6)
                off = -4 + (1.5 + 4) * min(max((abs(x) - 175) / 25, 0), 1)
                dup[u] = len(V)
                V.append((tuple(PP[u] + off * d),) + tuple(V[u][1:]))
            for t in range(0, len(ix), 3):
                tri = ix[t:t + 3]
                if max(abs(PP[k][0]) for k in tri) >= 140:
                    I += [dup[k] for k in tri]
        secs.append(dict(part[0], cat=cat, first_index=first, index_count=len(I) - first))
    m['vertices'], m['indices'], m['sections'] = V, I, secs
    P.write_p6m(path, m)
    return True


if __name__ == '__main__':
    files = sorted(glob.glob(os.path.join(sys.argv[1], 'body*.p6m')))
    done = sum(add(f) for f in files)
    print('inner: %d de %d cuerpos' % (done, len(files)))
