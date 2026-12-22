"""List the knocks in sensor recordings (CSV files from zha/tap_capture.py): time, size of the
largest jump between two samples per axis in mg, how long the disturbance lasted, and whether
the sensor's tap detector and its wake-up detector fired.   usage: knocks.py recording.csv ..."""
import csv, statistics, sys

def load(f):
    rows = [r for r in csv.reader(l for l in open(f) if not l.startswith('#'))][1:]
    t = [float(r[0]) for r in rows]
    v = [[float(r[1]), float(r[2]), float(r[3])] for r in rows]
    taps = [(float(r[0]), r[4]) for r in rows if r[4]]
    wakes = [(float(r[0]), r[5]) for r in rows if len(r) > 5 and r[5]]
    acted = [(float(r[0]), r[6]) for r in rows if len(r) > 6 and r[6]]
    acted += [(float(r[0]), 'ignored') for r in rows if len(r) > 7 and r[7]]
    return t, v, taps, wakes, acted

for f in sys.argv[1:]:
    t, v, taps, wakes, acted = load(f)
    rate = round((len(t) - 1) / t[-1])
    jax = [[0, 0, 0]] + [[abs(v[i][k] - v[i - 1][k]) for k in range(3)] for i in range(1, len(v))]
    jump = [max(a) for a in jax]
    pk = []
    for i, j in enumerate(jump):
        if j < 250:
            continue
        if pk and t[i] - t[pk[-1]] < 0.45:
            if j > jump[pk[-1]]:
                pk[-1] = i
        else:
            pk.append(i)
    print('== %s: %d Hz, %d knocks over 250 mg (0.45 s apart or more), %d tap marks, %d wake marks'
          % (f.split('/')[-1], rate, len(pk), len(taps), len(wakes)))
    print('      t    peak     x     y     z   busy_ms(>200mg)   tap    wake   lamp acted')
    used = set(); n_tap = n_wake = n_act = 0; sizes = []; busy = []
    half = int(rate * 0.35)
    for i in pk:
        # how long the disturbance lasts: first to last sample over 200 mg within 0.35 s either side
        w = [k for k in range(max(0, i - half), min(len(t), i + half + 1)) if jump[k] > 200]
        width = (t[w[-1]] - t[w[0]]) * 1000 + 1000 / rate if w else 0
        dt = [m for m in taps if t[i] - 0.06 <= m[0] <= t[i] + 0.4 and ('t', m) not in used]
        dw = [m for m in wakes if t[i] - 0.06 <= m[0] <= t[i] + 0.4 and ('w', m) not in used]
        for m in dt: used.add(('t', m))
        for m in dw: used.add(('w', m))
        da = [m for m in acted if t[i] - 0.06 <= m[0] <= t[i] + 0.75 and ('a', m) not in used]
        for m in da: used.add(('a', m))
        n_act += len(da)
        n_tap += bool(dt); n_wake += bool(dw); sizes.append(jump[i]); busy.append(width)
        print('  %6.2f %6.0f %5.0f %5.0f %5.0f        %4.0f          %-5s  %-5s  %s'
              % (t[i], jump[i], jax[i][0], jax[i][1], jax[i][2], width, dt[0][1] if dt else '-', dw[0][1] if dw else '-', ' '.join('ignored' if m[1] == 'ignored' else 'tap' for m in da) or '-'))
    stray_t = [m for m in taps if ('t', m) not in used]; stray_w = [m for m in wakes if ('w', m) not in used]
    if pk:
        print('   tap detector %d of %d, wake-up detector %d of %d; size median %.0f mg (%.0f to %.0f); busy median %.0f ms (%.0f to %.0f)'
              % (n_tap, len(pk), n_wake, len(pk), statistics.median(sizes), min(sizes), max(sizes), statistics.median(busy), min(busy), max(busy)))
    stray_a = [m for m in acted if ('a', m) not in used]
    print('   lamp judged %d of these knocks (tap or ignored) and %d time(s) elsewhere %s' % (n_act, len(stray_a), stray_a or ''))
    print('   marks away from any knock: tap %s, wake %s' % (stray_t, stray_w))
