# @category PES6
out=open(getScriptArgs()[0],"w")
for a in getScriptArgs()[1:]:
    f=getFunctionContaining(toAddr(a))
    out.write("== %s -> func %s\n"%(a,f.getEntryPoint() if f else None))
    if not f: continue
    for r in getReferencesTo(f.getEntryPoint()):
        c=getFunctionContaining(r.getFromAddress())
        out.write("  from %s in %s\n"%(r.getFromAddress(),c.getEntryPoint() if c else None))
out.close()
