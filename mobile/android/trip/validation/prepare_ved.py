"""Prepares real drives for checking the consumption model (see mobile/docs/consumption.md).

    python prepare_ved.py <VED folder with Data/> <N42W084.hgt.gz> <work folder> <output file>

Source: Vehicle Energy Dataset, github.com/gsoh/VED, Apache License 2.0. Needs numpy, pandas, scipy, py7zr, openpyxl
and about 4 GB of memory. Then: MILES_DRIVES=<output file> gradle :trip:test --tests '*RealDrivesTest*' -i

The output has one record per trip, little endian:
  int32 car, kind (0 petrol, 1 hybrid, 2 electric), training (0/1), seconds
  float64 day, mass kg, drag area m2, power kW, litres, rest hours, usual temperature, reference use, reference with fuel cut-off
  float32 speed[seconds] m/s, gradient[seconds]
"""
import glob, gzip, os, struct, sys
import numpy as np, pandas as pd, py7zr
from scipy.ndimage import gaussian_filter1d

ved, height_file, work, output = sys.argv[1:5]
COLUMNS = ['day', 'car', 'trip', 'ms', 'lat', 'lon', 'kmh', 'maf', 'rpm', 'load', 'oat', 'fuel_rate', 'ac_kw', 'ac_w', 'heater_w',
           'amp', 'soc', 'volt', 'stft1', 'stft2', 'ltft1', 'ltft2']


def read_cars():
    names = ['car', 'kind', 'cls', 'engine', 'gearbox', 'wheels', 'pounds']
    t = pd.concat([pd.read_excel(f'{ved}/Data/{f}') .set_axis(names, axis=1) for f in ('VED_Static_Data_ICE&HEV.xlsx', 'VED_Static_Data_PHEV&EV.xlsx')])
    e = t.engine.astype(str)
    t['litres'] = e.str.extract(r'(\d+\.\d)L')[0].astype(float)
    t['charged'], t['diesel'], t['kind'] = e.str.contains('T/C|S/C'), e.str.contains('DSL'), t.kind.str.strip()
    t['pounds'] = pd.to_numeric(t.pounds, errors='coerce')
    return t.set_index('car')


def height_model():
    h = np.frombuffer(gzip.open(height_file).read(), '>i2').reshape(3601, 3601).astype('f4')
    def at(lat, lon):
        y, x = (43 - lat) * 3600, (lon + 84) * 3600
        i, j = np.clip(y.astype(int), 0, 3599), np.clip(x.astype(int), 0, 3599)
        a, b = y - i, x - j
        return h[i, j] * (1 - a) * (1 - b) + h[i + 1, j] * a * (1 - b) + h[i, j + 1] * (1 - a) * b + h[i + 1, j + 1] * a * b
    return at


def resample(T, t, x, hold):
    """The logger repeats old values until a new one arrives: use the changes, and long constant stretches as such."""
    ok = np.isfinite(x)
    if ok.sum() < 2: return None
    t, x = t[ok], x[ok]
    change = np.flatnonzero(np.diff(x) != 0) + 1
    keep = np.zeros(len(t), bool)
    keep[0] = keep[-1] = True
    keep[change] = True
    for c, p in zip(change, np.r_[0, change[:-1]]):
        if t[c] - t[p] > hold:
            q = np.searchsorted(t, t[c] - 1.0)
            if p < q < c: keep[q] = True
    return np.interp(T, t[keep], x[keep])


def held(T, t, x):
    ok = np.isfinite(x)
    if not ok.any(): return None
    return x[ok][np.clip(np.searchsorted(t[ok], T, side='right') - 1, 0, None)]


def trim(T, t, g, names):
    parts = [p for p in (held(T, t, g[n].values.astype('f8')) for n in names) if p is not None]
    return np.mean(parts, 0) if parts else 0.0


def gradient(metres, z):
    """Heights along the road, smoothed over about 120 m; the map has bridges and noise."""
    g = np.arange(0, metres[-1] + 10, 10.0)
    slope = np.gradient(gaussian_filter1d(np.interp(g, metres, z), 12), 10.0) if len(g) > 2 else np.zeros(len(g))
    return np.interp(metres, g, np.clip(slope, -0.08, 0.08))


def trips_of(week, cars, height):
    for (car, trip), g in week.groupby(['car', 'trip'], sort=False):
        g = g.sort_values('ms', kind='stable').drop_duplicates('ms')
        t, c = g.ms.values / 1000, cars.loc[car]
        cuts = np.r_[0, np.flatnonzero(np.diff(t) > 8) + 1, len(t)]
        for a, b in zip(cuts[:-1], cuts[1:]):
            if b - a < 60 or t[b - 1] - t[a] < 120: continue
            q, s = g.iloc[a:b], t[a:b]
            T = np.arange(np.ceil(s[0]), np.floor(s[-1]) + 0.1)
            get = lambda name, hold: resample(T, s, q[name].values.astype('f8'), hold)
            raw = get('kmh', 1.6)
            if raw is None or raw.sum() / 3.6 < 1500: continue
            raw = raw / 3.6
            v = gaussian_filter1d(raw, 0.8)
            v[raw < 0.15] = 0
            slope = gradient(np.r_[0, np.cumsum((v[1:] + v[:-1]) / 2)], height(np.interp(T, s, q.lat.values), np.interp(T, s, q.lon.values)))
            oat = q.oat.dropna().median()
            r = dict(car=car, day=q.day.values[0] + s[0] / 86400, seconds=len(T), km=raw.sum() / 1000, v=v.astype('<f4'), slope=slope.astype('<f4'), oat=oat)

            rpm, load, maf, rate = get('rpm', 2.6), get('load', 2.6), get('maf', 2.6), get('fuel_rate', 2.6)
            amp, volt = get('amp', 1.6), held(T, s, q.volt.values.astype('f8'))
            burns = rate is not None and rate.max() > 0
            if amp is not None and volt is not None and (c.kind == 'EV' or (c.kind == 'PHEV' and not burns and (rpm is None or rpm.max() < 50))):
                kwh = -(amp * volt).sum() / 3.6e6
                if kwh > 0.05 and (maf is None or maf.sum() < 1): yield dict(r, kind=2, ref=kwh, cut=kwh)
                continue
            if c.kind not in ('ICE', 'HEV') or c.diesel or not c.litres > 0 or not c.pounds > 0 or burns: continue
            full = 1.184 * c.litres * (rpm if rpm is not None else 0) / 120   # g/s of air at full load
            if maf is None:
                if load is None or rpm is None: continue
                maf = load / 100 * full
            # Published formula: air mass flow, fuel trims, stoichiometric ratio 14.08, 745 g per litre.
            litres = maf * (1 + (trim(T, s, q, ['stft1', 'stft2']) + trim(T, s, q, ['ltft1', 'ltft2'])) / 100) / 14.08 / 745
            if not 1.5 < litres.sum() / r['km'] * 100 < 60: continue
            # When the car coasts in gear air still flows, but no fuel is injected. The formula does not know that.
            share = maf / np.maximum(full, 1e-6)
            coasting = (rpm > 1050) & (v > 4) & (np.gradient(v) < -0.15) & (share < 0.19) if rpm is not None else np.zeros(len(T), bool)
            yield dict(r, kind=1 if c.kind == 'HEV' else 0, ref=litres.sum(), cut=litres[~coasting].sum())


def usual_temperature(t):
    """Season of Ann Arbor from the thermometers of the cars, without the weather of the single day."""
    ok = t.oat.between(-30, 45)
    daily = t[ok].groupby(np.floor(t.day[ok])).oat.median()
    X = lambda d: np.c_[np.ones(len(d)), np.cos(2 * np.pi * (d - 81) / 365.25), np.sin(2 * np.pi * (d - 81) / 365.25)]
    c, *_ = np.linalg.lstsq(X(daily.index.values), daily.values, rcond=None)
    print('usual temperature: mean %.1f, %.1f in January; single days differ by %.1f' % (c[0], c[0] + c[1], np.std(daily.values - X(daily.index.values) @ c)))
    return X(t.day.values) @ c


def mass_and_shape(t, cars):
    """The list only has weight classes and displacement: typical values for the rest, from the EPA test car lists."""
    c = cars.loc[t.car]
    kg = c.pounds.values * 0.45359237
    drag = np.interp(kg, [1130, 1360, 1590, 1810, 2040, 2270, 2500, 2720], [.64, .66, .70, .71, .78, .87, 1.0, 1.14])
    v = c.litres.values
    usual = np.interp(v, [1.0, 1.4, 1.6, 1.8, 2.0, 2.4, 2.5, 3.0, 3.5, 3.7, 4.3, 5.3, 6], [60, 80, 92, 102, 110, 128, 133, 190, 205, 215, 240, 270, 290])
    kw = np.where(c.charged, v * 75, usual)
    hybrid = np.select([v <= 1.6, v <= 1.8, v <= 2.0, v <= 2.6], [73, 100, 115, 145], 200)
    kw = np.where(t.kind == 1, hybrid, kw)
    # Three electric models, known by their engine: kerb weight + driver, drag area, power.
    known = {'EV': (1624, .29 * 2.27, 80), 1.4: (1845, .28 * 2.21, 111), 1.5: (1737, .285 * 2.2, 111)}
    for i, (kind, k, l) in enumerate(zip(t.kind, c.kind, v)):
        if kind == 2: kg[i], drag[i], kw[i] = known['EV'] if k == 'EV' else known.get(l, (1700, .62, 100))
    return kg, drag, kw, np.where(t.kind == 2, 0, np.nan_to_num(v))


cars, height, found, last_end = read_cars(), height_model(), [], []
os.makedirs(work, exist_ok=True)
for archive in sorted(glob.glob(f'{ved}/Data/*.7z')):
    with py7zr.SevenZipFile(archive) as z: z.extractall(work)
    for f in sorted(glob.glob(f'{work}/**/*.csv', recursive=True)):
        week = pd.read_csv(f).set_axis(COLUMNS, axis=1)
        ends = week.groupby(['car', 'trip']).agg(day=('day', 'first'), a=('ms', 'min'), b=('ms', 'max')).reset_index()
        last_end.append(pd.DataFrame(dict(car=ends.car, start=ends.day + ends.a / 8.64e7, end=ends.day + ends.b / 8.64e7)))
        found += trips_of(week, cars, height)
        os.remove(f)
        print(os.path.basename(f), len(found), flush=True)

t = pd.DataFrame(found)
t['usual'] = usual_temperature(t)
ends = {car: g.end.sort_values().values for car, g in pd.concat(last_end).groupby('car')}
t['rest'] = [(d - e[i - 1]) * 24 if (i := np.searchsorted(e := ends[c], d - 1e-6)) > 0 else np.nan for c, d in zip(t.car, t.day)]
rng, chosen = np.random.default_rng(0), []
for (kind, car), g in t.groupby(['kind', 'car']):
    if kind == 2 and len(g) < 20: continue
    chosen.append(g if kind == 2 else g.sample(min(len(g), 60 if kind == 1 else 40), random_state=rng.integers(1 << 30)))
t = pd.concat(chosen).sort_values(['kind', 'car', 'day'])
t['train'] = False
for kind, g in t.groupby('kind'):
    ids = np.sort(g.car.unique())
    t.loc[g.index[g.car.isin(np.random.default_rng(3).choice(ids, len(ids) // 2, replace=False))], 'train'] = True
t['kg'], t['drag'], t['kw'], t['l'] = mass_and_shape(t, cars)
with open(output, 'wb') as o:
    for r in t.itertuples():
        o.write(struct.pack('<4i9d', r.car, r.kind, r.train, r.seconds, r.day, r.kg, r.drag, r.kw, r.l, r.rest, r.usual, r.ref, r.cut))
        o.write(r.v.tobytes() + r.slope.tobytes())
print(t.groupby(['kind', 'train']).agg(cars=('car', 'nunique'), trips=('car', 'size'), km=('km', 'sum')))
print('electric training cars', sorted(t[(t.kind == 2) & t.train].car.unique()))
