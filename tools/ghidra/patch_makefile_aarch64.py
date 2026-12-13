#!/usr/bin/env python3
"""Parchea el Makefile del descompilador de Ghidra para compilar en aarch64 (linux_arm_64).

El Makefile (Ghidra 11.2) trata cualquier Linux que no sea x86_64 como x86_32 (hay un TODO de arm64):
sin este parche un `make` en aarch64 pone `ARCH_TYPE=-m32` y `OSDIR=linux_x86_32`.

Uso:
    patch_makefile_aarch64.py [RUTA_AL_MAKEFILE]      (por defecto ./Makefile)
"""
import os
import sys

OLD = """ifeq ($(ARCH),x86_64)
  ARCH_TYPE=-m64
  OSDIR=linux_x86_64
else
  ARCH_TYPE=-m32
  OSDIR=linux_x86_32
endif"""

NEW = """ifeq ($(ARCH),x86_64)
  ARCH_TYPE=-m64
  OSDIR=linux_x86_64
else ifeq ($(ARCH),aarch64)
  ARCH_TYPE=
  OSDIR=linux_arm_64
else
  ARCH_TYPE=-m32
  OSDIR=linux_x86_32
endif"""


def main(argv):
    if len(argv) > 1 and argv[1] in ("-h", "--help"):
        print(__doc__)
        return 0
    path = argv[1] if len(argv) > 1 else "Makefile"
    if not os.path.isfile(path):
        sys.exit("no existe %s" % path)
    s = open(path, encoding="utf-8", errors="surrogateescape").read()
    if "linux_arm_64" in s:
        print("[ghidra] %s ya tiene el caso aarch64" % path)
        return 0
    if OLD not in s:
        sys.exit("[ghidra] %s no tiene el bloque de Linux esperado" % path)
    open(path, "w", encoding="utf-8", errors="surrogateescape").write(s.replace(OLD, NEW, 1))
    print("[ghidra] %s: aarch64 -> linux_arm_64" % path)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
