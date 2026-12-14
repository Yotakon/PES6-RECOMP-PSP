#!/usr/bin/env bash
# Helper: run a Ghidra headless postScript against the existing PES6 project.
# Usage: tools/ghidra/ghidra.sh <ScriptName.py> [args...]
# Requires the project at build/ghidra_proj (name PES6), program build/EBOOT.elf.
# PES6_PROGRAM=select.ovl targets an imported overlay instead of the ELF.
#
# Runs on macOS (pyghidra venv + the brew JDK 21) and on Termux/aarch64 (the JDK's own
# analyzeHeadless with the java from PATH; the aarch64 native decompiler is built in
# vendor/ghidra_11.2_PUBLIC/Ghidra/Features/Decompiler/os/linux_arm_64 and shipped in the
# ghidra-termux-11.2 release).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
GHIDRA_ABS="$ROOT/vendor/ghidra"
PROJ="$ROOT/build/ghidra_proj"
PROG="${PES6_PROGRAM:-EBOOT.elf}"
PY="$ROOT/build/pyghidra_venv/bin/python"

if [ -d /opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home ]; then
    export JAVA_HOME=/opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home
fi
if [ -x "$PY" ] && "$PY" -c 'import pyghidra' 2>/dev/null; then
    exec "$PY" -m pyghidra.ghidra_launch --install-dir "$GHIDRA_ABS" \
        ghidra.app.util.headless.AnalyzeHeadless "$PROJ" PES6 -process "$PROG" \
        -scriptPath "$ROOT/tools/ghidra" -postScript "$@"
fi
exec "$GHIDRA_ABS/support/analyzeHeadless" "$PROJ" PES6 -process "$PROG" \
    -scriptPath "$ROOT/tools/ghidra" -postScript "$@"
