import re,sys,statistics as st
L=[];cur=None;fps=0;W=[]
for l in open(sys.argv[1],errors='replace'):
    m=re.search(r'([\d.]+) fps *$',l)
    if m: fps=float(m[1])
    if 'jobs/s: ' in l: cur=[];L.append((fps,cur));continue
    m=re.search(r'job: (- )?(\w+) (\d+x\d+) (\d+) cmds (-?[\d.]+) ms idle ([\d.]+)',l)
    if m and cur is not None: cur.append((m[2],m[3],int(m[4]),float(m[5]),float(m[6])))
print('fps frames busy idle draws | median ms: 60x33, 480x270, compute | p90 60x33 | 1080p 1-draw median')
for p,x in L:
    n=sum(a[1]=='4096x2048' and b[1]!='4096x2048' for a,b in zip(x,x[1:]))
    if not n: continue
    g=lambda s,c=None:[j[3] for j in x if j[1]==s and 0<j[3]<1000 and (c is None or j[2]==c)] or [0]
    q=sorted(g('60x33'));
    print('%5.1f %2d %6.1f %5.1f %5d | %.3f %.3f %.3f | %.3f | %.3f'%(p,n,sum(max(j[3],0) for j in x if j[3]<1000)/n,sum(j[4] for j in x if j[4]<1000)/n,sum(j[2] for j in x if j[0]!='compute')/n,st.median(q),st.median(g('480x270')),st.median(g('0x0')),q[int(len(q)*.9)],st.median(g('1920x1080',1))))
