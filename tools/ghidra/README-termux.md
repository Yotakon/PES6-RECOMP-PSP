# Ghidra 11.2 en Termux (aarch64) con sus módulos

Release: `ghidra-termux-11.2` — asset `ghidra-termux-11.2-modules.tar.gz`.

Contiene lo desarrollado/compilado en el teléfono para Ghidra 11.2 (JDK 21 de Termux):

- `Ghidra/Extensions/ghidra-allegrex/` — extensión Allegrex/PSP v20.1 (instrucciones
  Allegrex/VFPU y loader ELF de PSP; `kotcrab/ghidra-allegrex`).
- `Ghidra/Extensions/ee-reloaded/` — extensión R5900 (EE de PS2) compilada desde fuente
  contra Ghidra 11.2: procesador R5900 con MMI y VU0 macro/COP2 y loader ELF de PS2.
- `Ghidra/Features/Decompiler/os/linux_arm_64/{decompile,sleigh}` — descompilador nativo
  aarch64 compilado en Termux (`ghidra_opt` + `sleigh_opt`, sin BFD).
- `tools/ghidra/` — scripts propios (`DecompileAt`, `DecompileMany`, `Xrefs`,
  `FindVuMacro`, `FindCalls`, `ListSyms`, `FindPointerTables`, `TestDecomp`, etc.).

## Instalar en Termux

```bash
# 1. Ghidra 11.2 oficial (el único con JDK 21 de Termux)
curl -L --retry 3 -o /tmp/ghidra.zip \
  https://github.com/NationalSecurityAgency/ghidra/releases/download/Ghidra_11.2_build/ghidra_11.2_PUBLIC_20240926.zip
unzip -q /tmp/ghidra.zip -d "$HOME/PES6-RECOMP-PSP/vendor"
ln -sfn ghidra_11.2_PUBLIC "$HOME/PES6-RECOMP-PSP/vendor/ghidra"

# 2. Módulos de este release
gh release download ghidra-termux-11.2 -R Yotakon/PES6-RECOMP-PSP \
  -p ghidra-termux-11.2-modules.tar.gz -O /tmp/ghidra-termux-11.2-modules.tar.gz
tar -xzf /tmp/ghidra-termux-11.2-modules.tar.gz -C "$HOME/PES6-RECOMP-PSP/vendor/ghidra_11.2_PUBLIC"
```

El tar se desempaqueta directamente sobre `vendor/ghidra_11.2_PUBLIC/`. Los scripts propios
también están versionados en el repo (`tools/ghidra/`).

## Uso headless

```bash
# Proyecto y programa ya importados; ver docs/01-recon-ghidra.md
tools/ghidra/ghidra.sh DecompileAt.py 089943DC "$(pwd)/build/decomp_entry.c"

# Importar con el procesador Allegrex/PSP o R5900/PS2
vendor/ghidra/support/analyzeHeadless build/ghidra_proj PES6 -import build/EBOOT.elf \
  -processor "Allegrex:LE:32:default" -scriptPath tools/ghidra -postScript TestDecomp.py
vendor/ghidra/support/analyzeHeadless build/ghidra_ps2_prog_r5900 pes2 \
  -import data/SLES_543.62 -processor "R5900:LE:32:default"
```

Con `analyzeHeadless` hay que pasar `-scriptPath tools/ghidra` o da `Script not found`.
Detalle y notas de compilación en `docs/20-mantenimiento.md` (§ Ghidra en Termux).
