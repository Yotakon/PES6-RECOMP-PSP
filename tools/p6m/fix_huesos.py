#!/usr/bin/env python3
"""Corrige los cuerpos P6M de PC publicados el 20 dic (indices de hueso sin la paleta de PC).

    fix_huesos.py DIRECTORIO     (en el sitio; usa huesos_pc.json, junto a este script)

Solo toca archivos cuyo SHA-1 es el de la version vieja y comprueba el SHA-1 del resultado."""
import hashlib, json, os, sys
sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import p6m_lib as P


def sha(b):
    return hashlib.sha1(b).hexdigest()


def fix(path, row):
    m = P.read_p6m_file(path)
    table = row['huesos']
    out = []
    for v in m['vertices']:
        v = list(v)
        v[4] = tuple(table[str(j)] if w else z for j, w, z in zip(v[4], v[5], row['cero']))
        out.append(tuple(v))
    m['vertices'] = out
    data = P.pack_p6m(m)
    if sha(data) != row['bien']:
        raise SystemExit('%s: el resultado no coincide' % path)
    open(path, 'wb').write(data)


if __name__ == '__main__':
    rows = json.load(open(os.path.join(HERE, 'huesos_pc.json')))
    done = same = other = 0
    for name, row in sorted(rows.items()):
        path = os.path.join(sys.argv[1], name)
        h = sha(open(path, 'rb').read())
        if h == row['mal']:
            fix(path, row)
            done += 1
        elif h == row['bien']:
            same += 1
        else:
            other += 1
    print('huesos: %d corregidos, %d ya bien, %d distintos (sin tocar)' % (done, same, other))
