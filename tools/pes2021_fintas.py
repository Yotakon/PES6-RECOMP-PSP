#!/usr/bin/env python3
"""Extrae las tablas de fintas de PES 2021 (lectura estatica; ver docs/86).
Uso: pes2021_fintas.py PES2021.exe Animetable.bin Animation.bin anim_infos.json SALIDA_DIR"""
import sys, struct, json, collections
exe, table, motion, infos, out = sys.argv[1:]
E = open(exe, 'rb').read()
pe = struct.unpack_from('<I', E, 0x3c)[0]
nsec = struct.unpack_from('<H', E, pe+6)[0]; opt = struct.unpack_from('<H', E, pe+20)[0]
base = struct.unpack_from('<Q', E, pe+48)[0]
secs = [struct.unpack_from('<4I', E, pe+24+opt+i*40+8) for i in range(nsec)]  # vsize, va, rsize, raw
def rd(fmt, va):
    for _, rva, rs, raw in secs:
        if rva <= va-base < rva+rs: return struct.unpack_from(fmt, E, raw+va-base-rva)
    raise SystemExit('direccion fuera del exe: %x (otra version del juego)' % va)

cmd = rd('<88i', 0x1425ec130)                      # comando -> tipo (por pie)
kinds = [rd('<4H', 0x1425ec290+k*8) for k in range(0x98)]  # tipo -> 4 grupos (clase de velocidad)
limits = rd('<19f', 0x1425e36c0); sector = rd('<18B', 0x1425e3710)
rate = rd('<31f', 0x1425e3790)

T = open(table, 'rb').read(); N = len(T)//72
def rec(g, s):
    r = struct.unpack_from('<I', T, (g*18+s)*4)[0]
    return (r & 0x1fff)-1, (r >> 13) & 1           # id de animacion (-1 = ninguna), espejo

A = json.load(open(infos, 'rb'))['animations']
M = open(motion, 'rb').read()
recs = []
for i in range(len(M)//36):
    w = struct.unpack_from('<I', M, i*36)[0]; z, x = struct.unpack_from('<2f', M, i*36+8)
    recs.append((z, x, w & 0x1fff))
recs.sort()
import bisect
keys = [r[0] for r in recs]
names = collections.defaultdict(set)
for e in A.values():
    z, x = e['root_pos_blend_z'], e['root_pos_blend_x']
    for j in range(bisect.bisect_left(keys, z-2e-3), len(recs)):
        if recs[j][0] > z+2e-3: break
        if abs(recs[j][1]-x) < 2e-3: names[recs[j][2]].add(e['file_name'])

groups, anims = {}, {}
for v in kinds:
    for g in v:
        if g >= N: continue
        G = [rec(g, s) for s in range(18)]
        if all(a < 0 for a, _ in G): continue
        groups[g] = G
        for a, _ in G:
            if a >= 0: anims[a] = sorted(names.get(a, []))
c2k = {i: [cmd[2*i] & 0xffff, cmd[2*i+1] & 0xffff] for i in range(44)}
json.dump({'comando_a_tipo': c2k, 'tipo_a_grupos': dict(enumerate(map(list, kinds))),
           'grupos': groups, 'animaciones': anims, 'limites_sector': limits,
           'sector': list(sector), 'tabla_ritmo': rate},
          open(out+'/pes2021_fintas.json', 'w'), separators=(',', ':'))

def nm(a): return ' / '.join(anims[a]) if anims[a] else 'sin nombre (#%d)' % a
with open(out+'/pes2021_fintas_tablas.md', 'w') as f:
    f.write('# Fintas PES 2021: tipo -> animacion\n\nGenerado por `tools/pes2021_fintas.py`. '
            'V0..V3 = clase de velocidad; s = sector (0..17); (E) = espejada.\n')
    for k, v in enumerate(kinds):
        if k == 0x97 or not any(g in groups for g in v): continue
        cs = ['0x%02X' % c for c, ks in c2k.items() if k in ks and k != 0x97]
        f.write('\n## Tipo 0x%02X%s\n\n' % (k, ' (comando %s)' % ', '.join(cs) if cs else ''))
        done = {}
        for c, g in enumerate(v):
            if g not in groups: f.write('- V%d: sin animaciones\n' % c); continue
            if g in done: f.write('- V%d: igual que V%d\n' % (c, done[g])); continue
            done[g] = c
            d = collections.defaultdict(list)
            for s, (a, m) in enumerate(groups[g]):
                if a >= 0: d[a, m].append(str(s))
            f.write('- V%d (grupo %d): ' % (c, g) + '; '.join(
                's%s %s%s' % (','.join(s), nm(a), ' (E)' if m else '') for (a, m), s in d.items()) + '\n')
print('grupos', len(groups), 'animaciones', len(anims), 'sin nombre', sum(not v for v in anims.values()))
