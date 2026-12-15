# @category PES6
lo=toAddr(getScriptArgs()[1]); hi=toAddr(getScriptArgs()[2])
out=open(getScriptArgs()[0],"w")
for f in currentProgram.getFunctionManager().getFunctions(lo,True):
    if f.getEntryPoint().compareTo(hi)>0: break
    out.write("%s\n"%f.getEntryPoint())
out.close()
