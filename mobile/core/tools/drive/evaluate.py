#!/usr/bin/env python3
"""Compares drive_test results with the car's own radar and speed sensors.

usage: evaluate.py <drives folder> <results folder> [--csv table.csv]

<drives folder>/<name>/truth_*.csv and <results folder>/<name>.csv must match by name.
"""
import argparse
import glob
import os
import sys

import numpy as np

CLOSING_IN, TOO_CLOSE, PERSON_AHEAD = 1, 2, 3

# The radar distances of the data set do not start at the front bumper. Checked with six
# standing cars of known width and with their number plates (305 mm) at 4 to 9 m: the radar
# reads 0.6 to 1.0 m, on average 0.8 m, more than lens to rear bumper, without a trend over
# the distance. drive_test gets 1.7 m from lens to front bumper. Gap = radar - 0.8 - 1.7.
RADAR_TO_GAP = 2.5


def read(path):
    a = np.genfromtxt(path, delimiter=',', names=True, dtype=float, usecols=None, invalid_raise=False)
    return np.atleast_1d(a)


def result(path):
    with open(path) as f:
        head = f.readline().strip().split(',')
        rows = [line.rstrip('\n').split(',') for line in f]
    cols = {n: np.array([float(r[i]) for r in rows]) for i, n in enumerate(head[:-1])}
    cols['tracks'] = [[tuple(map(float, x.split(':'))) for x in r[-1].split(';') if x] for r in rows]
    return cols


def radar_lead(radar, t, speed, curvature):
    """Nearest object the radar followed in our lane, for every time in t.

    Standing objects need a second look: guard rails and signs reflect too. They
    count only if the radar first saw them moving, or when we drive slowly.
    """
    n = len(t)
    x, v = np.full(n, np.nan), np.full(n, np.nan)
    if radar is None:
        return x, v
    lane = 0.5*np.interp(radar['t'], t, curvature)*(radar['ahead']+RADAR_TO_GAP)**2
    own = np.interp(radar['t'], t, speed)
    moving = own+radar['relative_speed'] > 1.5
    seen_moving, start, ok = {}, {}, np.zeros(len(radar), bool)
    for i, r in enumerate(radar):
        k = r['address']
        if r['new'] > 0.5 or k not in start or r['t']-start[k][1] > 0.3:
            start[k] = [r['t'], r['t']]
            seen_moving[k] = False
        start[k][1] = r['t']
        seen_moving[k] |= bool(moving[i])
        ok[i] = r['t']-start[k][0] > 0.5 and (seen_moving[k] or own[i] < 4) and abs(r['right']-lane[i]) < 1.4 and 0.5 < r['ahead'] < 150
    rt, ra, rv = radar['t'][ok], radar['ahead'][ok], radar['relative_speed'][ok]
    for i, now in enumerate(t):
        a, b = np.searchsorted(rt, [now-0.12, now+0.03])
        if b > a:
            j = a+np.argmin(ra[a:b])
            x[i], v[i] = ra[j]+rv[j]*(now-rt[j]), rv[j]
    return x, v


def confirmed(tracks, x, v, ttc):
    """The radar must see contact ahead with what we saw: same distance, same speed. Guard rails echo everywhere."""
    for seen, rx, rv, left in zip(tracks, x, v, ttc):
        if left < 5.0 and any(o[6] and abs(o[2]-rx) < 0.3*rx+3 and abs(o[4]-rv) < max(4, 0.4*abs(rv)) for o in seen):
            return True
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('drives')
    ap.add_argument('results')
    ap.add_argument('--csv')
    args = ap.parse_args()
    bins = [(0, 15), (15, 30), (30, 50), (50, 80)]
    err, sig, rel_v, cover, shown_far = {b: [] for b in bins}, [], [], {b: [0, 0, 0] for b in bins}, 0
    speed_err, pitch_err, yaw_err, slope_err, conv, hours, wrong = [], [], [], [], [], 0.0, [0, 0]
    alarms, missed, urgent, rows, first = [], [], 0, [], 40.0
    names = sorted(os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(args.results, '*.csv')))
    for name in names:
        d = os.path.join(args.drives, name)
        r = result(os.path.join(args.results, name+'.csv'))
        t = r['t']
        if len(t) < 100:
            print('too short:', name)
            continue
        hours += (t[-1]-t[0])/3600
        s = read(d+'/truth_speed.csv')
        true_v = np.interp(t, s['t'], s['speed'])
        known = np.isfinite(r['speed_sigma'])
        speed_err += list((r['speed']-true_v)[known])
        p = read(d+'/truth_pose.csv')
        straight = np.isfinite(p['yaw'])
        if straight.sum() > 100 and r['valid'].any():
            i = np.argmax(r['valid'] > 0)
            conv.append(t[i]-t[0])
            pitch_err.append(np.degrees(np.median(r['pitch'][r['valid'] > 0])-np.nanmedian(p['pitch'])))
            yaw_err.append(np.degrees(np.median(r['yaw'][r['valid'] > 0])-np.nanmedian(p['yaw'])))
        elif straight.sum() > 100:
            conv.append(np.nan)
        # gradient over 4 s windows from the surveyed height
        if (r['slope_valid'] > 0).any():
            alt, dist = np.interp(t, p['t'], p['altitude']), np.concatenate([[0], np.cumsum(np.diff(t)*true_v[1:])])
            k = 80
            if len(t) > 3*k:
                dd = dist[k:]-dist[:-k]
                g = np.where(dd > 25, (alt[k:]-alt[:-k])/np.maximum(dd, 1), np.nan)
                m = np.convolve(r['slope'], np.ones(k)/k, 'valid')[1:len(g)+1]
                good = np.isfinite(g[:len(m)]) & (r['slope_valid'][k:k+len(m)] > 0)
                slope_err += list(100*(m-g[:len(m)])[good])
        rp = d+'/truth_radar.csv'
        radar = read(rp) if os.path.exists(rp) else None
        if radar is not None:
            radar['ahead'] -= RADAR_TO_GAP
        rx, rv = radar_lead(radar, t, true_v, r['curvature'])
        have, sure = r['lead'] > 0, (r['lead'] > 0) & (r['lead_reliable'] > 0)
        for b in bins:
            q = (rx >= b[0]) & (rx < b[1])
            cover[b][0] += int(q.sum())
            cover[b][1] += int((q & have & (abs(r['lead_x']-rx) < 0.35*rx+3)).sum())
            cover[b][2] += int((q & sure & (abs(r['lead_x']-rx) < 0.35*rx+3)).sum())
            m = q & sure
            err[b] += list((r['lead_x']-rx)[m]/rx[m])
            if b[1] <= 50:
                rel_v += list((r['lead_v']-rv)[m])
                sig += list(abs(r['lead_x']-rx)[m]/np.maximum(r['lead_sigma'][m], 1e-3))
        # a lead we are sure about where the radar has nothing at all near it
        if radar is not None:
            for i in np.flatnonzero(sure)[::5]:
                if r['lead_x'][i] > 60:
                    continue
                a, b = np.searchsorted(radar['t'], [t[i]-0.3, t[i]+0.3])
                near = (abs(radar['ahead'][a:b]-r['lead_x'][i]) < 0.3*r['lead_x'][i]+3) & (abs(radar['right'][a:b]) < 4.5)
                wrong[0] += 1
                wrong[1] += int(not near.any())
        # warnings: is there really something ahead that we close in on?
        ttc = np.where((rv < -0.5), rx/np.maximum(-rv, 1e-3), np.inf)
        kinds = np.where(r['level'] >= 2, r['alert'], 0)
        begin = np.flatnonzero((kinds > 0) & (np.concatenate([[0], np.diff(r['serial'])]) != 0))
        for i in begin:
            k = int(kinds[i])
            w = slice(max(0, i-10), i+40)
            real = {CLOSING_IN: confirmed(r['tracks'][w], rx[w], rv[w], ttc[w]),
                    TOO_CLOSE: np.nanmin(np.append(rx[w]/np.maximum(true_v[w], 1), 99)) < 1.0}.get(k)
            alarms.append((name, round(t[i]-t[0], 1), k, int(r['level'][i]), real))
        danger = (ttc < 2.4) & (rx < 60) & (true_v > 5)
        i = 0
        while i < len(t):
            if danger[i] and danger[i:i+6].all():
                j = i
                while j < len(t) and danger[max(0, j-10):j+1].any():
                    j += 1
                if t[i]-t[0] > first:
                    urgent += 1
                    if not ((r['alert'] == CLOSING_IN) & (r['level'] >= 2))[max(0, i-60):j+10].any():
                        missed.append((name, round(t[i]-t[0], 1), round(float(np.nanmin(ttc[i:j])), 1), round(float(rx[i]), 1)))
                i = j+20
            else:
                i += 1
        rows.append((name, np.mean(have), np.mean(sure), len(begin)))

    def q(a, p):
        a = np.asarray(a, float)
        return float(np.nanpercentile(a, p)) if a.size else float('nan')

    print(f'{len(rows)} drives, {hours:.2f} h')
    print(f'own speed error       median {q(np.abs(speed_err), 50):.2f}  95% {q(np.abs(speed_err), 95):.2f} m/s')
    print(f'gradient error        median {q(np.abs(slope_err), 50):.2f}  95% {q(np.abs(slope_err), 95):.2f} %-points')
    print(f'calibration           done in {np.isfinite(conv).sum()}/{len(conv)} drives, median after {q(conv, 50):.0f} s; '
          f'pitch error median {q(np.abs(pitch_err), 50):.2f} max {q(np.abs(pitch_err), 100):.2f} deg, yaw {q(np.abs(yaw_err), 50):.2f} / {q(np.abs(yaw_err), 100):.2f} deg')
    for b in bins:
        e, c = err[b], cover[b]
        if c[0]:
            print(f'lead {b[0]:3d}-{b[1]:3d} m         radar {c[0]:6d} moments, seen {100*c[1]/c[0]:5.1f} %, shown with distance {100*c[2]/c[0]:5.1f} %, '
                  f'error median {100*q(np.abs(e), 50):4.1f} %  90% {100*q(np.abs(e), 90):4.1f} %  bias {100*q(e, 50):+5.1f} %')
    print(f'closing speed error   median {q(np.abs(rel_v), 50):.2f}  90% {q(np.abs(rel_v), 90):.2f} m/s (reliable, below 50 m)')
    print(f'error / own sigma     68% {q(sig, 68):.2f}  95% {q(sig, 95):.2f}  (1 and 2 = honest)')
    print(f'lead without radar    {wrong[1]} of {wrong[0]} checks')
    for k, n in ((CLOSING_IN, 'closing in'), (TOO_CLOSE, 'too close'), (PERSON_AHEAD, 'person')):
        a = [x for x in alarms if x[2] == k]
        bad = [x for x in a if x[4] is False]
        print(f'warnings {n:12s} {len(a)}, not confirmed by radar {len(bad)}' + (f' = {len(bad)/hours:.1f} per hour' if hours else ''))
        for x in (a if k == PERSON_AHEAD else bad)[:12]:
            print('     ', x[0], f'at {x[1]} s')
    print(f'urgent moments (radar: contact in < 2.4 s, after {first:.0f} s) {urgent}, without warning {len(missed)}')
    for x in missed[:12]:
        print('     ', x[0], f'at {x[1]} s, contact in {x[2]} s, {x[3]} m')
    if args.csv:
        with open(args.csv, 'w') as f:
            f.write('drive,lead_seen,lead_reliable,warnings\n')
            f.writelines(','.join(map(str, x))+'\n' for x in rows)


if __name__ == '__main__':
    sys.exit(main())
