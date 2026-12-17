#!/usr/bin/env python3
# Origen: Yotakon/PES-PSP, rama pes6-kitserver (tools/analisis y tools/). Copia adaptada para PES6-RECOMP-PSP.
"""Pone en un stad1_main.bin de la PSP el bloque de parametros del estadio de PS2 (2026-11-24).

Uso: PES6_PS2_TEXT=<0_text.afs de PS2> estadio_params.py ENTRADA.bin KO_MODELO_PS2 SALIDA.bin [--todo]
  El ultimo trozo del bloque 3 (416 bytes: cabecera {0x10, 0x48, 0xF0} + registro de escena en +0x10) lleva por estadio y variante de clima los
  indicadores que el motor lee para la lluvia y la nieve (byte 2 = lluvia, byte 3 = precipitacion; en estadios cubiertos quedan a 0 aunque la variante
  sea de lluvia). Se sustituye el de la plantilla PSP por el del grupo PS2 (KO = 6949 + 11k).
"""
import os, struct, sys
AQUI = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, AQUI); import estadio_armar as ea  # noqa: E402
import pes6_afs  # noqa: E402


def blob_ps2(ko):
    with open(os.environ['PES6_PS2_TEXT'], 'rb') as f:
        _, toc = pes6_afs.read_toc(f)
        f.seek(toc[ko][0]); e = f.read(toc[ko][1])
    return ea.sub_partir(ea.partir(e)[3][1])[-1]


def main():
    a = sys.argv[1:]
    if len(a) < 3:
        print(__doc__); return
    ent, ko, salida = a[0], int(a[1]), a[2]
    bl = ea.partir(open(ent, 'rb').read())
    s3 = ea.sub_partir(bl[3][1])
    nuevo = blob_ps2(ko)
    assert len(nuevo) == len(s3[-1]) == 416, (len(nuevo), len(s3[-1]))
    s3[-1] = nuevo
    bl[3] = (bl[3][0], ea.sub_juntar(s3))
    open(salida, 'wb').write(ea.juntar(bl))
    print('escrito', salida)


if __name__ == '__main__':
    main()
