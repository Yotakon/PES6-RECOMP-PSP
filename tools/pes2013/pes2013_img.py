#!/usr/bin/env python3
"""Inspecciona y extrae IMG de PES 2013 PC (contenedor AFS + ficheros WESYS).

Procedencia: copia de `~/PES-PSP/kitserver11/tools/pes2013_img.py` (repo
Yotakon/PES-PSP, rama PES2011PSP) para el port nativo de PES 2013. No se
modifica alli.

Formato verificado sobre los IMG originales de PES 2013 PC (agosto 2012):

  AFS (cabecera de 16 bytes)
    +0x00  "AFS\\0"
    +0x04  u32 n_slots
    +0x08  u32 inicio_datos (alineado; coincide con el offset de la entrada 0)
    +0x0C  u32 0
    +0x10  n_slots x (u32 offset, u32 tamano)   <- la tabla empieza en 0x10

  La ultima entrada de la tabla (slot n_slots-1) es un terminador de tamano 0 que
  repite el offset del ultimo fichero; no es un fichero real. Konami nombra sus
  ficheros con ID 1-based: AFS indice 0 = unnamed_1.bin, indice N = unnamed_(N+1).bin.
  Comprobado en dt04.img (indice 21 = unnamed_22 = lista de balones), dt0b.img
  (36 balones = unnamed_1..unnamed_36) y dt0e.img (235 animaciones + terminador).

  Entrada (WESYS)
    +0x00  u8 0, u8 1, u8 bandera   (bandera: 1 = zlib, 0 = sin comprimir)
    +0x03  "WESYS"
    +0x08  u32 tamano_guardado
    +0x0C  u32 tamano_descomprimido (0 si bandera = 0)
    +0x10  cuerpo: zlib si bandera = 1, tal cual si bandera = 0
    El cuerpo descomprimido es un contenedor de trozos:
      u32 n_trozos, u32 8, n_trozos x (u32 offset, u32 tamano, u32 tipo=0xFFFFFFF0),
      u32 0 (terminador), y a continuacion los trozos.

Los IMG de audio (dt00_*.img, dt01, dt02, dt11) NO usan WESYS; la herramienta los
marca como "audio/desconocido" y solo lista sus entradas.

Uso:
  pes2013_img.py list IMG [--offset N] [--limit N] [--json]
  pes2013_img.py info IMG ID [--hex N]
  pes2013_img.py extract IMG DIRSALIDA (--all | --entradas 1,2,5 | --rango 131-200)
                 [--decomp] [--trozos] [--sobrescribir]

ID es el numero de Konami (unnamed_ID.bin), no el indice de la tabla AFS.

Ejemplos:
  pes2013_img.py list "/sdcard/Pro Evolution Soccer 2013/img/dt0c.img" --limit 5
  pes2013_img.py info "/sdcard/Pro Evolution Soccer 2013/img/dt0c.img" 131
  pes2013_img.py extract ".../dt0e.img" ~/PES-PSP/assets/pes2013/dt0e --all
"""
import argparse
import hashlib
import json
import os
import struct
import sys
import zlib

MAGIC_AFS = b"AFS\0"
MAGIC_WESYS = b"WESYS"
TIPO_TROZO = 0xFFFFFFF0


def abrir_img(ruta):
    """Devuelve (fichero, n_entradas, inicio_datos, entradas[(offset, tamano)])."""
    f = open(ruta, "rb")
    cab = f.read(16)
    if len(cab) < 16 or cab[:4] != MAGIC_AFS:
        f.close()
        raise ValueError("no es un IMG AFS de PES: %r" % cab[:8])
    n, inicio, rsv = struct.unpack("<III", cab[4:16])
    if n <= 0 or n > 5_000_000:
        f.close()
        raise ValueError("numero de entradas no valido: %d" % n)
    tabla = f.read(8 * n)
    if len(tabla) < 8 * n:
        f.close()
        raise ValueError("tabla de entradas truncada")
    entradas = [struct.unpack_from("<II", tabla, 8 * i) for i in range(n)]
    return f, n, inicio, entradas


def leer_entrada(f, entradas, idx):
    if not 0 <= idx < len(entradas):
        raise IndexError("indice fuera de rango: %d" % idx)
    off, tam = entradas[idx]
    f.seek(off)
    return f.read(tam)


def descomprimir(datos):
    """Devuelve (bandera, tamano_descomprimido_declarado, cuerpo). WESYS o no."""
    if len(datos) < 16 or datos[3:8] != MAGIC_WESYS:
        return None, None, None
    bandera = datos[2]
    guardado, declarado = struct.unpack_from("<II", datos, 8)
    if bandera == 1:
        try:
            cuerpo = zlib.decompress(datos[16:])
        except zlib.error as e:
            raise ValueError("zlib invalido en la entrada: %s" % e)
    elif bandera == 0:
        cuerpo = datos[16:]
    else:
        return bandera, declarado, None
    return bandera, declarado, cuerpo


def trozos(cuerpo):
    """Lee el contenedor de trozos del cuerpo descomprimido."""
    if not cuerpo or len(cuerpo) < 12:
        return []
    n = struct.unpack_from("<I", cuerpo, 0)[0]
    if n > 100_000:
        return []
    out = []
    for k in range(n):
        p = 8 + 12 * k
        if p + 12 > len(cuerpo):
            break
        off, tam, tipo = struct.unpack_from("<III", cuerpo, p)
        if off + tam > len(cuerpo):
            break
        out.append((off, tam, tipo))
    return out


def firma_bytes(d):
    if not d:
        return "-"
    txt = "".join(chr(c) for c in d[:8] if 32 <= c < 127)
    return txt if len(txt) >= 3 else d[:4].hex()


def firma(cuerpo):
    if not cuerpo:
        return "-"
    tr = trozos(cuerpo)
    ini = tr[0][0] if tr else 0
    return firma_bytes(cuerpo[ini:ini + 8])


def resumen_entrada(f, entradas, idx):
    datos = leer_entrada(f, entradas, idx)
    bandera, declarado, cuerpo = descomprimir(datos)
    tr = trozos(cuerpo)
    try:
        ch0 = cuerpo[tr[0][0]:tr[0][0] + 8] if tr and tr[0][1] else cuerpo[:8]
    except TypeError:
        ch0 = b""
    return {
        "id": idx + 1,
        "indice": idx,
        "offset": entradas[idx][0],
        "tam": entradas[idx][1],
        "wesys": bandera is not None,
        "bandera": bandera,
        "descomprimido": len(cuerpo) if cuerpo is not None else None,
        "declarado": declarado,
        "trozos": sum(1 for t in tr if t[1]),
        "trozos_total": len(tr),
        "firma": firma_bytes(ch0),
        "sha256": hashlib.sha256(datos).hexdigest()[:16],
    }


def cmd_list(args):
    f, n, inicio, entradas = abrir_img(args.img)
    fin = min(n, args.offset + args.limit) if args.limit else n
    filas = []
    for i in range(args.offset, fin):
        if not entradas[i][1]:
            filas.append({"id": i + 1, "indice": i, "offset": entradas[i][0], "tam": 0,
                          "wesys": False, "bandera": None, "descomprimido": None,
                          "declarado": None, "trozos": 0, "firma": "vacio",
                          "sha256": ""})
            continue
        filas.append(resumen_entrada(f, entradas, i))
    if args.json:
        json.dump({"img": args.img, "entradas": n, "inicio_datos": inicio,
                   "filas": filas}, sys.stdout, indent=1)
        print()
        return
    print("%s: %d slots (el ultimo es terminador), datos en 0x%X" %
          (os.path.basename(args.img), n, inicio))
    print("%6s %5s %10s %9s %5s %9s %6s  %s" %
          ("UNNAMED", "IDX", "OFFSET", "TAM", "COMP", "DESCOMP", "TROZOS", "FIRMA"))
    for r in filas:
        comp = {1: "zlib", 0: "no", None: "-"}.get(r["bandera"], "?")
        print("%6d %5d 0x%08X %9d %5s %9s %6d  %s" %
              (r["id"], r["indice"], r["offset"], r["tam"], comp,
               r["descomprimido"] if r["descomprimido"] is not None else "-",
               r["trozos"], r["firma"]))


def cmd_info(args):
    f, n, inicio, entradas = abrir_img(args.img)
    idx = args.id - 1
    if not 0 <= idx < n:
        raise SystemExit("ID fuera de rango (1..%d)" % n)
    datos = leer_entrada(f, entradas, idx)
    r = resumen_entrada(f, entradas, idx)
    print("unnamed_%d (indice AFS %d): offset 0x%X, %d bytes, sha256(16) %s" %
          (r["id"], r["indice"], r["offset"], r["tam"], r["sha256"]))
    if r["wesys"]:
        print("WESYS: bandera=%d (%s), declarado=%d, descomprimido=%s" %
              (r["bandera"], "zlib" if r["bandera"] == 1 else "sin comprimir",
               r["declarado"], r["descomprimido"]))
    else:
        print("sin cabecera WESYS (audio u otro formato)")
    print("cabecera:", datos[:32].hex(" "))
    if args.hex:
        print("primeros %d bytes:" % args.hex)
        for i in range(0, min(args.hex, len(datos)), 16):
            print("  %06X  %s" % (i, datos[i:i + 16].hex(" ")))
    _, _, cuerpo = descomprimir(datos)
    tr = trozos(cuerpo)
    if tr:
        print("trozos: %d (%d vacios)" %
              (sum(1 for t in tr if t[1]), sum(1 for t in tr if not t[1])))
        print("%5s %9s %9s  %s" % ("K", "OFFSET", "TAM", "TIPO"))
        for k, (off, tam, tipo) in enumerate(tr):
            marca = firma_bytes(cuerpo[off:off + 12]) if tam else "-"
            print("%5d 0x%07X %9d  0x%08X  %s" % (k, off, tam, tipo, marca))


def cmd_extract(args):
    f, n, inicio, entradas = abrir_img(args.img)
    if args.all:
        ids = list(range(1, n + 1))
    elif args.entradas:
        ids = [int(x, 0) for x in args.entradas.split(",") if x.strip()]
    elif args.rango:
        a, _, b = args.rango.partition("-")
        ids = list(range(int(a, 0), int(b, 0) + 1))
    else:
        raise SystemExit("indica --all, --entradas o --rango")
    os.makedirs(args.salida, exist_ok=True)
    escritos = 0
    for pid in ids:
        i = pid - 1
        if not 0 <= i < n:
            print("aviso: ID %d fuera de rango, se omite" % pid)
            continue
        if not entradas[i][1]:
            continue
        datos = leer_entrada(f, entradas, i)
        _, _, cuerpo = descomprimir(datos)
        base = os.path.join(args.salida, "unnamed_%d" % pid)
        if args.decomp and cuerpo is not None:
            ruta = base + ".bin"
            contenido = cuerpo
        else:
            ruta = base + ".bin"
            contenido = datos
        if args.trozos and cuerpo is not None:
            tr = trozos(cuerpo)
            sub = base + "_trozos"
            os.makedirs(sub, exist_ok=True)
            for k, (off, tam, _) in enumerate(tr):
                with open(os.path.join(sub, "trozo_%03d.bin" % k), "wb") as g:
                    g.write(cuerpo[off:off + tam])
            escritos += len(tr)
            continue
        if os.path.exists(ruta) and not args.sobrescribir:
            print("existe, se omite: %s" % ruta)
            continue
        with open(ruta, "wb") as g:
            g.write(contenido)
        escritos += 1
    print("%d ficheros escritos en %s" % (escritos, args.salida))


def main():
    p = argparse.ArgumentParser(
        description="Lista, inspecciona y extrae IMG AFS/WESYS de PES 2013 PC.")
    sub = p.add_subparsers(dest="cmd", required=True)

    lp = sub.add_parser("list", help="lista las entradas del IMG")
    lp.add_argument("img")
    lp.add_argument("--offset", type=int, default=0)
    lp.add_argument("--limit", type=int, default=0)
    lp.add_argument("--json", action="store_true")
    lp.set_defaults(func=cmd_list)

    ip = sub.add_parser("info", help="detalle de una entrada (cabecera y trozos)")
    ip.add_argument("img")
    ip.add_argument("id", type=lambda s: int(s, 0),
                    help="ID de Konami (unnamed_ID.bin)")
    ip.add_argument("--hex", type=int, default=0)
    ip.set_defaults(func=cmd_info)

    ep = sub.add_parser("extract", help="extrae entradas a DIRSALIDA")
    ep.add_argument("img")
    ep.add_argument("salida")
    g = ep.add_mutually_exclusive_group()
    g.add_argument("--all", action="store_true")
    g.add_argument("--entradas", help="lista separada por comas (p. ej. 1,3,131)")
    g.add_argument("--rango", help="a-b (inclusive)")
    ep.add_argument("--decomp", action="store_true",
                    help="escribe el cuerpo descomprimido (sin cabecera WESYS)")
    ep.add_argument("--trozos", action="store_true",
                    help="escribe cada trozo del cuerpo en una subcarpeta")
    ep.add_argument("--sobrescribir", action="store_true")
    ep.set_defaults(func=cmd_extract)

    args = p.parse_args()
    try:
        args.func(args)
    except (ValueError, IndexError, OSError) as e:
        sys.exit("error: %s" % e)


if __name__ == "__main__":
    main()
