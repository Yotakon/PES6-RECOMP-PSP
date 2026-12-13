# Lista simbolos cuyo nombre contiene un texto.
# @category PES6
# @runtime Jython
pat = getScriptArgs()[0] if len(getScriptArgs()) > 0 else "Tex"
st = currentProgram.getSymbolTable()
n = 0
for s in st.getAllSymbols(True):
    nm = s.getName()
    if pat.lower() in nm.lower():
        print("%s %s" % (s.getAddress(), nm))
        n += 1
print("total %d" % n)
