import json,subprocess,sys,shlex,re,os
W,D,a=sys.argv[1:4]
B=f"{D}/build-{a}"
db=json.loads(subprocess.run(["ninja","-C",B,"-t","compdb"],capture_output=True,text=True).stdout[0:] or "[]")
out={}
for e in db:
    f=e["file"]
    if not (f.endswith(".c") and "/src/asahi/" in os.path.abspath(os.path.join(B,f))): continue
    c=shlex.split(e["command"])
    if "-c" not in c: continue
    r=[];i=0
    while i<len(c):
        if c[i] in("-o","-MF","-MQ"): i+=2; continue
        if c[i] in("-MD","-c"): i+=1; continue
        r.append(c[i]); i+=1
    p=subprocess.run(r+["-fsyntax-only","-w","-Xclang","-fdump-record-layouts-simple"],cwd=B,capture_output=True,text=True)
    if p.returncode: print("FAIL",f,p.stderr[:200],file=sys.stderr)
    for m in re.finditer(r"\*\*\* Dumping AST Record Layout\nType: (.*)\n\nLayout: <ASTRecordLayout\n\s+Size:(\d+)\n(?:.*\n)*?\s+FieldOffsets: \[(.*?)\]>",p.stdout):
        out[m[1]]=(int(m[2]),m[3])
json.dump(out,open(f"{W}/layout/{a}.json","w")); print(a,len(out))
