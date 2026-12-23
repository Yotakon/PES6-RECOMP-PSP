#!/usr/bin/env python3
"""Tablas de mando y de balón de las fintas de PES 2021 (docs/86).

  pes2021_fintas_mando.py constant_match.bin anim_infos.json pes2021_fintas.json SALIDA_DIR

constant_match.bin sale de dt18 (common/match/constant); anim_infos.json de dt13.
"""
import json, struct, sys

cm, infos, fintas, out = sys.argv[1:5]
d = open(cm, 'rb').read()
n, h = struct.unpack_from('<2I', d, 0)
for i in range(n):
    o, size, nm = struct.unpack_from('<3I', d, h + 12 * i)
    if d[nm:d.index(b'\0', nm)] == b'feintCommand.o':
        s = d[o:o + size]
        break
else:
    sys.exit('no hay feintCommand.o')
u = lambda o: struct.unpack_from('<I', s, o)[0]
f = lambda o: struct.unpack_from('<f', s, o)[0]
st = lambda o: s[u(o):s.index(b'\0', u(o))].decode()

kinds = [st(0xB0 + 4 * i) for i in range(44)]
entradas = []
for i in range(35):
    meta = 0x1BA0 + 24 * i
    ini = u(meta + 4)
    pasos = []
    for j in range(6):
        p = ini + 32 * j
        boton = st(p + 12)
        if boton.startswith('---'):
            continue
        pasos.append({'control': boton, 'tipo': st(p + 24).replace('COMMAND_', ''),
                      'centro': f(p), 'min': f(p + 8), 'max': f(p + 4),
                      'x16': f(p + 16), 'x20': f(p + 20), 'tiempo': round(f(p + 28), 3)})
    finta = st(meta + 12).replace('FEINT_KIND_', '')
    entradas.append({'comando': next((k for k, v in enumerate(kinds) if v.endswith('_' + finta)), None),
                     'finta': finta, 'activa': u(meta + 8) != 0, 'angulo': st(meta + 16),
                     'espejo': u(meta + 20) != 0, 'pasos': pasos})
json.dump(entradas, open(out + '/pes2021_fintas_mando.json', 'w'), indent=1)

md = ['# PES 2021: entrada de mando de cada finta', '',
      'De `constant_match.bin` > `feintCommand.o`. Ángulos relativos al cuerpo (o al rival):',
      '0 = frente, 90 = izquierda, -90 = derecha, ±180 = atrás. Los pasos con `espejo` valen para ambos lados.',
      'Las entradas marcadas "no" vienen desactivadas. El tiempo está en segundos; su uso exacto por tipo',
      'de paso no se ha verificado en el código.', '',
      '| Cmd | Finta | Activa | Espejo | Pasos (control, tipo, centro [rango], tiempo) |',
      '|---|---|---|---|---|']
for e in entradas:
    pasos = '; '.join(f"{p['control']} {p['tipo']} {p['centro']:g} [{p['min']:g},{p['max']:g}]"
                      + (f" {p['tiempo']:g}s" if p['tiempo'] else '') for p in e['pasos'])
    cmd = '—' if e['comando'] is None else f"{e['comando']:02X}"
    md.append(f"| {cmd} | {e['finta']} | {'sí' if e['activa'] else 'no'} | {'sí' if e['espejo'] else 'no'} | {pasos} |")
open(out + '/pes2021_fintas_mando.md', 'w').write('\n'.join(md) + '\n')

usadas = set(json.dumps(json.load(open(fintas))['animaciones']).split('"'))
J = json.load(open(infos))
huesos = J['lists']['skeleton']
balon = {}
for a in J['animations'].values():
    if a.get('file_name') in usadas:
        balon[a['file_name']] = {
            'cuadros': a['end_frame'], 'root_fin': [a['root_pos_blend_x'], a['root_pos_blend_z']],
            'toques': [{'cuadro': t['hit_frame'], 'hueso': huesos[t['hit_bone']],
                        'balon': [round(t['ball_pos_%s' % c], 2) for c in 'xyz'],
                        'desde_hueso': [round(t['hit_offset_%s' % c], 2) for c in 'xyz']}
                       for t in a['hit_data']]}
json.dump(balon, open(out + '/pes2021_fintas_balon.json', 'w'), indent=1, sort_keys=True)
print('entradas', len(entradas), 'animaciones con balón', len(balon))
for k in ('feintrun_doubletouch_3_3_000_y0_in_in_ver21', 'feint_doubletouch_0_3_000_sole',
          'feintrun_doubletouch_3_3_000_sole', 'feintrun_heellift_3_3_000'):
    print(k, json.dumps(balon.get(k)))
