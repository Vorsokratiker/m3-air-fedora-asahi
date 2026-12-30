#!/usr/bin/env python3
# framecost.py FILE...: GPU ms per frame by kind of job, from HK_G15_PRINT_JOBS lists in the level
import re,sys,collections
for f in sys.argv[1:]:
    L=[];cur=None;fps=[];last=0
    for l in open(f,errors='replace'):
        m=re.search(r'([\d.]+) fps *$',l)
        if m: last=float(m[1])
        if 'jobs/s: ' in l:
            cur=[];L.append(cur);d=int(re.search(r'(\d+) draws',l)[1])
            if last and d/last>250: fps.append(last)
            continue
        m=re.search(r'job: (- )?(\w+) (\d+x\d+) (\d+) cmds (-?[\d.]+) ms idle ([\d.]+)',l)
        if m and cur is not None: cur.append((m[2],m[3],int(m[4]),float(m[5]),float(m[6])))
    L=[x for x in L if sum(j[1]=='1920x1080' and j[2]>50 for j in x)>3]
    F=sum(1 for l in L for j in l if j[1]=='4096x2048' and j[2]==0) or 1; t=collections.Counter(); idle=0
    for l in L:
        for k,s,n,d,i in l:
            if d<1000: t['compute' if k=='compute' else 'shadow maps' if s=='8192x8192' else ('main 50+ draws' if n>=50 else 'main 2-49 draws' if n>1 else 'full-screen draw' if n else 'main empty') if s=='1920x1080' else 'smaller targets']+=max(d,0)
            idle+=i if i<1000 else 0
    print(f"{f.split('/')[-1]}: level {sum(fps)/max(len(fps),1):.1f} fps mean of {len(fps)} (last {fps[-6:]}), {F} frames, GPU {sum(t.values())/F:.1f} + idle {idle/F:.1f} ms/frame"); print('   ',', '.join(f'{k} {v/F:.1f}' for k,v in t.most_common()))
