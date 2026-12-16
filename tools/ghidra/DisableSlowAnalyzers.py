# @category PES6
# Desactiva los analizadores lentos (pila, Function ID, Decompiler Parameter ID) en
# imports grandes (overlays PS2 de 3-4 MB) para que el analisis base termine rapido.
# Uso headless: -preScript DisableSlowAnalyzers.py
for opt in ("Stack", "Function ID", "Decompiler Parameter ID"):
    setAnalysisOption(currentProgram, opt, "false")
print("DisableSlowAnalyzers: Stack, Function ID, Decompiler Parameter ID off")
