#!/usr/bin/env python3
# playframes.py FILE...: GPU ms per frame while Doom is in front (lists where it was minimised are left out)
import re,sys,collections
for f in sys.argv[1:]:
    L=[];cur=None;fps=0
    for l in open(f,errors='replace'):
        m=re.search(r'([\d.]+) fps *$',l)
        if m: fps=float(m[1])
        if 'jobs/s: ' in l: cur=[];L.append((fps,cur));continue
        m=re.search(r'job: (- )?(\w+) (\d+x\d+) (\d+) cmds (-?[\d.]+) ms idle ([\d.]+)',l)
        if m and cur is not None: cur.append((m[2],m[3],int(m[4]),float(m[5]),float(m[6])))
    F=0;T=collections.Counter();N=collections.Counter();idle=0;P=[];D=0;skip=0
    for p,x in L:
        n=sum(a[1]=='4096x2048' and b[1]!='4096x2048' for a,b in zip(x,x[1:]))
        if not n or sum(j[1]=='1920x1080' and j[2]>50 for j in x)<=3: continue
        if sum(j[4] for j in x if j[4]<1000)/n>=5: skip+=1;continue
        F+=n;P.append(p);idle+=sum(j[4] for j in x if j[4]<1000);D+=sum(j[2] for j in x if j[0]!='compute')
        for k,s,c,d,i in x:
            g='compute' if k=='compute' else 'shadow' if s=='8192x8192' else ('1080p 50+' if c>=50 else '1080p 2-49' if c>1 else '1080p 1 draw' if c else '1080p empty') if s=='1920x1080' else 'smaller'
            N[g]+=1
            if d<1000: T[g]+=max(d,0)
    if not F: print(f,'no clean frames, skipped',skip);continue
    print(f"{f.split('/')[-1]}: {len(P)} lists (+{skip} minimised), {F} frames, {sum(P)/len(P):.1f} fps ({min(P)}-{max(P)}), {sum(N.values())/F:.0f} jobs, {D/F:.0f} draws, GPU {sum(T.values())/F:.1f} + idle {idle/F:.1f} ms")
    print('   ',', '.join(f'{k} {v/F:.1f} ({N[k]/F:.1f})' for k,v in T.most_common()))
