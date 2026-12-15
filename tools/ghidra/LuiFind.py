# @category PES6
# functions that load several of given float hi-halves via lui
want = set(int(x,16) for x in getScriptArgs()[1:])
fm = currentProgram.getFunctionManager()
out = open(getScriptArgs()[0],"w")
for f in fm.getFunctions(True):
    seen=set(); n=0
    for ins in currentProgram.getListing().getInstructions(f.getBody(), True):
        n+=1
        if ins.getMnemonicString()=="lui":
            try: v=ins.getScalar(1).getUnsignedValue()
            except: continue
            if v in want: seen.add(v)
    if len(seen)>=2: out.write("%s ins=%d %s\n"%(f.getEntryPoint(),n,sorted(hex(s) for s in seen)))
out.close()
