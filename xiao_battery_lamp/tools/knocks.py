"""List the knocks in sensor recordings (CSV files from zha/tap_capture.py): time, size of the
largest jump between two samples per axis in mg, how long the signal stayed over 500 mg, and
whether the sensor's own tap detector fired.   usage: knocks.py recording.csv ..."""
import csv,sys,statistics
def load(f):
    rows=[r for r in csv.reader(l for l in open(f) if not l.startswith('#'))][1:]
    return [float(r[0]) for r in rows], [[float(r[1]),float(r[2]),float(r[3])] for r in rows], [(float(r[0]),r[4]) for r in rows if r[4]]
for f in sys.argv[1:]:
    t,v,marks=load(f)
    jax=[[0,0,0]]+[[abs(v[i][k]-v[i-1][k]) for k in range(3)] for i in range(1,len(v))]
    jump=[max(a) for a in jax]
    pk=[]
    for i,j in enumerate(jump):
        if j<250: continue
        if pk and t[i]-t[pk[-1]]<0.45:
            if j>jump[pk[-1]]: pk[-1]=i
        else: pk.append(i)
    print('==',f.split('/')[-1],': %d knocks over 250 mg (0.45 s apart or more), %d detector marks'%(len(pk),len(marks)))
    print('      t    peak     x     y     z   width_over_500mg_ms   detector')
    used=set(); det_n=0; sizes=[]
    for i in pk:
        # how long the signal stays busy around the peak: samples over 500 mg within +-0.25 s
        w=[k for k in range(max(0,i-13),min(len(t),i+14)) if jump[k]>500]
        width=(t[w[-1]]-t[w[0]])*1000+19 if w else 0
        det=[m for m in marks if t[i]-0.06<=m[0]<=t[i]+0.4 and m not in used]
        for m in det: used.add(m)
        det_n+=bool(det); sizes.append(jump[i])
        print('  %6.2f %6.0f %5.0f %5.0f %5.0f        %4.0f             %s'%(t[i],jump[i],jax[i][0],jax[i][1],jax[i][2],width,', '.join(m[1] for m in det)))
    print('   detected %d of %d; peak sizes: median %.0f, smallest %.0f, largest %.0f mg; unmatched marks %s'%(det_n,len(pk),statistics.median(sizes),min(sizes),max(sizes),[m for m in marks if m not in used]))
