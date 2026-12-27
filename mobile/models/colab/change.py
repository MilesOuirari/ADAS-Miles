"""The artificial changes of the training pictures, for whole batches on the card.

Same draws and same ranges as `disturb`, `sample` and `cut_out` in ../scene, ../facing and ../users, which work picture by
picture on the processor. Two processor cores can prepare 40 pictures a second that way, a card wants several times as many.
`draw_*` only makes numbers (numpy, one generator, so that a run can be continued); the rest works on tensors [N, 3, H, W],
BGR, 0..255, and gives the same result for the same numbers. test_colab.py compares both ways.
"""
import math

import cv2
import numpy as np
import torch
import torch.nn.functional as F

import scene_data

GREY, NOTHING, OTHER = 114.0, scene_data.NOTHING, scene_data.S['OTHER']
REACH = 5                                                     # half width of the blur kernels
MOST_DROPS = 24
LUMA = [16, 11, 10, 16, 24, 40, 51, 61, 12, 12, 14, 19, 26, 58, 60, 55, 14, 13, 16, 24, 40, 57, 69, 56, 14, 17, 22, 29, 51, 87, 80, 62,
        18, 22, 37, 56, 68, 109, 103, 77, 24, 35, 55, 64, 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99]
CHROMA = [17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99] + [99] * 32


def on(device, values):
    return torch.as_tensor(np.asarray(values), device=device)


# ---------------------------------------------------------------- where the pixels come from

def warp(pictures, back, width, height, fine=1):
    """What a camera sees whose pixels x lie at `back` [N, 2, 3] @ (x, y, 1) of `pictures` [N, H, W, 3] (bytes).

    `fine`: samples per pixel and direction. One is right for enlarging, a reduced picture needs the mean of several.
    """
    n, h, w = pictures.shape[:3]
    y, x = torch.meshgrid(*[(torch.arange(k * fine, device=back.device, dtype=torch.float32) + 0.5) / fine - 0.5 for k in (height, width)], indexing='ij')
    at = torch.stack((x, y, torch.ones_like(x)), -1).view(1, -1, 3) @ back.transpose(1, 2)
    at = ((2 * at + 1) / torch.tensor([w, h], device=back.device, dtype=torch.float32) - 1).view(n, height * fine, width * fine, 2)
    out = F.grid_sample(pictures.permute(0, 3, 1, 2).float() - GREY, at, mode='bilinear', padding_mode='zeros', align_corners=False)
    return (F.avg_pool2d(out, fine) if fine > 1 else out) + GREY


def seen(pictures, slots, back, scale, width, height):
    """`warp` for pictures out of a pool, each with as many samples as its scale (output / stored pixels) needs."""
    out = torch.empty(len(slots), 3, height, width, device=back.device)
    need = np.where(scale >= 0.8, 1, np.where(scale >= 0.45, 2, 3))
    for fine in (1, 2, 3):
        k = np.nonzero(need == fine)[0]
        for part in np.array_split(k, math.ceil(len(k) / 16)) if len(k) else ():     # small parts: 1 GB less at the peak
            p = on(back.device, part)
            out[p] = warp(pictures[on(back.device, slots[part])], back[p], width, height, fine)
    return out


def inverse(m):
    """[N, 2, 3] of a turn with scaling and shift -> the way back."""
    a, b, c, d = m[:, 0, 0], m[:, 0, 1], m[:, 1, 0], m[:, 1, 1]
    q = np.stack([np.stack([d, -b], 1), np.stack([-c, a], 1)], 1) / (a * d - b * c)[:, None, None]
    return np.concatenate([q, -q @ m[:, :, 2:]], 2)


def flipped(back, flip, width):
    """The way back for pictures that are mirrored afterwards: x becomes width - 1 - x."""
    out = back.copy()
    out[flip, :, 2] += out[flip, :, 0] * (width - 1)
    out[flip, :, 0] *= -1
    return out


def nearest(codes, rows, back, width, height):
    """Labels [N, H, W] at the places given by `back`; outside the picture (its lower `rows` may be padding) NOTHING."""
    y, x = torch.meshgrid(*[torch.arange(k, device=back.device, dtype=torch.float32) for k in (height, width)], indexing='ij')
    at = torch.stack((x, y, torch.ones_like(x)), -1).view(1, -1, 3) @ back.transpose(1, 2)
    u, v = torch.floor(at[..., 0] + 0.5).long(), torch.floor(at[..., 1] + 0.5).long()
    w = codes.shape[2]
    inside = (u >= 0) & (v >= 0) & (u < w) & (v < rows[:, None])
    got = codes.flatten(1).gather(1, torch.where(inside, v * w + u, 0))
    return torch.where(inside, got, NOTHING).view(-1, height, width)


# ---------------------------------------------------------------- light, weather, camera

def draw_changes(rng, n, height, width, labelled):
    """The random numbers of scene_data.disturb for n pictures. `labelled`: with the changes that need the labels."""
    u = lambda a, b, *more: rng.uniform(a, b, (n, *more)).astype(np.float32)        # noqa: E731
    p = lambda share: rng.random(n) < share                                         # noqa: E731
    d = dict(dark=p(0.25), colour=p(0.8), balance=u(0.85, 1.18, 3), contrast=u(0.6, 1.4), light=u(-30, 30), colourful=u(0.2 if labelled else 0.6, 1.6),
             dusk=u(1.2, 2.6), dim=u(0.25, 0.8), tint=u(0.75, 1.0, 3), curved=p(0.5), curve=u(0.6, 1.7),
             haze=p(0.3), slope=u(-1, 1, 2), thick=u(0.1, 0.5), veil=u(140, 255),
             wet=p(0.15), smear=u(0.7, 1.2), drops=rng.integers(3, 25, n), drop_x=rng.integers(0, max(1, width // 4), (n, MOST_DROPS)),
             drop_y=rng.integers(0, max(1, height // 4), (n, MOST_DROPS)), drop_r=rng.integers(1, 7, (n, MOST_DROPS)),
             noisy=p(0.7), noise=u(0, 1), brighten=rng.random(n), again=p(0.05), lift=u(0.5, 0.9),
             packed=p(0.3), quality=rng.integers(35, 90, n), kernels={},
             bonnet=p(0.2) if labelled else np.zeros(n, bool), top=u(0.78, 0.98), middle=u(0.2, 0.8), arch=u(-40, 120), shade=u(0, 110, 3), shine=u(0.6, 1.4, 2))
    d['noise'] = np.where(d['dark'], 1 + 13 * d['noise'], 1 + 6 * d['noise']).astype(np.float32)
    kind = rng.random(n)
    for i in np.nonzero(kind < 0.3)[0]:
        full = np.zeros((2 * REACH + 1,) * 2, np.float32)
        if kind[i] < 0.2:
            sigma = rng.uniform(0.4, 1.3)
            size = min(2 * REACH + 1, int(round(sigma * 8 + 1)) | 1)
            line = cv2.getGaussianKernel(size, sigma).astype(np.float32)
            k, start = line @ line.T, REACH - size // 2
        else:                                                 # shake
            size = int(rng.integers(3, 8))
            k, a = np.zeros((size, size), np.float32), rng.uniform(0, np.pi)
            cv2.line(k, *[tuple(int(round(size / 2 - .5 + s * size / 2 * v)) for v in (np.cos(a), np.sin(a))) for s in (-1, 1)], 1.0)
            k, start = k / max(k.sum(), 1), REACH - size // 2
        full[start:start + size, start:start + size] = k
        d['kernels'][int(i)] = full
    return d


def smooth(x, sigma):
    """Gaussian blur of the whole batch."""
    r = int(math.ceil(3 * sigma))
    k = torch.exp(-0.5 * (torch.arange(-r, r + 1, device=x.device, dtype=torch.float32) / sigma) ** 2)
    k, c = k / k.sum(), x.shape[1]
    x = F.conv2d(F.pad(x, (r, r, 0, 0), mode='replicate'), k.view(1, 1, 1, -1).expand(c, 1, 1, -1), groups=c)
    return F.conv2d(F.pad(x, (0, 0, r, r), mode='replicate'), k.view(1, 1, -1, 1).expand(c, 1, -1, 1), groups=c)


def packed(x, quality):
    """What a JPEG file of this quality leaves of the picture: colours at half size, blocks of 8 x 8 waves, rounded."""
    n, _, h, w = x.shape
    b, g, r = torch.floor(x.clamp(0, 255)).unbind(1)
    y = 0.299 * r + 0.587 * g + 0.114 * b
    colour = torch.stack((0.564 * (b - y), 0.713 * (r - y)), 1)
    k = torch.arange(8, device=x.device, dtype=torch.float32)
    wave = torch.cos((2 * k[None] + 1) * k[:, None] * math.pi / 16) * 0.5
    wave[0] = math.sqrt(1 / 8)
    scale = torch.where(quality < 50, 5000 / quality, 200 - 2 * quality).view(-1, 1, 1, 1, 1, 1)

    def rounded(v, table):
        c, hh, ww = v.shape[1:]
        v = F.pad(v, (0, -ww % 8, 0, -hh % 8), mode='replicate')
        blocks = v.view(n, c, v.shape[2] // 8, 8, v.shape[3] // 8, 8).permute(0, 1, 2, 4, 3, 5)
        q = torch.floor((torch.tensor(table, device=x.device, dtype=torch.float32).view(8, 8) * scale + 50) / 100).clamp(1, 255)
        blocks = wave.T @ (torch.round(wave @ blocks @ wave.T / q) * q) @ wave
        return blocks.permute(0, 1, 2, 4, 3, 5).reshape(n, c, v.shape[2], v.shape[3])[:, :, :hh, :ww]

    y = rounded(y[:, None] - 128, LUMA)[:, 0] + 128
    small = F.avg_pool2d(F.pad(colour, (0, w % 2, 0, h % 2), mode='replicate'), 2)
    cb, cr = F.interpolate(rounded(small, CHROMA), scale_factor=2, mode='bilinear', align_corners=False)[:, :, :h, :w].unbind(1)
    return torch.round(torch.stack((y + 1.772 * cb, y - 0.344 * cb - 0.714 * cr, y + 1.402 * cr), 1)).clamp(0, 255)


@torch.backends.cudnn.flags(benchmark=False)                  # another number of blurred pictures every time: nothing to try out
def change(x, d, codes=None):
    """scene_data.disturb for a batch. codes [N, H / 2, W / 2]: gets OTHER where a bonnet is drawn into the picture."""
    n, _, h, w = x.shape
    device = x.device
    full = lambda name: on(device, d[name]).view(n, *[-1] * (np.ndim(d[name]) - 1), *[1] * (4 - np.ndim(d[name])))      # noqa: E731
    power = lambda v, e: 255 * (v.clamp(0, 255) / 255) ** e                         # noqa: E731
    across, down = torch.linspace(-1, 1, w, device=device), torch.linspace(-1, 1, h, device=device)[:, None]

    y = (x * full('balance') - 128) * full('contrast') + 128 + full('light')
    grey = y.mean(1, keepdim=True)
    x = torch.where(full('colour'), grey + (y - grey) * full('colourful'), x).clamp(0, 255)
    dark = full('dark')
    x = torch.where(dark, power(x, full('dusk')) * full('dim') * full('tint'), torch.where(full('curved') & ~dark, power(x, full('curve')), x))
    k = np.nonzero(d['haze'])[0]
    if len(k):
        a, b = on(device, d['slope'][k]).view(-1, 2, 1, 1, 1).unbind(1)
        veil = (0.5 + a * across + b * down).clamp(0, 1) * on(device, d['thick'][k]).view(-1, 1, 1, 1)
        k = on(device, k)
        x[k] = x[k] + (on(device, d['veil'])[k].view(-1, 1, 1, 1) - x[k]) * veil
    k = np.nonzero(d['wet'])[0]
    if len(k):                                                # drops and dirt
        there = on(device, np.arange(MOST_DROPS) < d['drops'][k, None])
        cx, cy, r = (on(device, d[name][k]).view(len(k), -1, 1, 1).float() for name in ('drop_x', 'drop_y', 'drop_r'))
        gy, gx = torch.meshgrid(torch.arange(h // 4, device=device), torch.arange(w // 4, device=device), indexing='ij')
        spots = ((((gx - cx) ** 2 + (gy - cy) ** 2 <= (r + 0.3) ** 2) & there[:, :, None, None]).any(1)[:, None]).float()
        spots = F.interpolate(smooth(spots, 1.2), size=(h, w), mode='bilinear', align_corners=False)
        k, strength = on(device, k), on(device, d['smear'][k]).view(-1, 1, 1, 1)
        x[k] = x[k] + (smooth(x[k], 6.0) * strength - x[k]) * spots
    if d['kernels']:
        k = on(device, list(d['kernels']))
        kernels = on(device, np.stack(list(d['kernels'].values()))).repeat_interleave(3, 0)[:, None]
        wide = F.pad(x[k], (REACH,) * 4, mode='reflect').reshape(1, 3 * len(k), h + 2 * REACH, w + 2 * REACH)
        x[k] = F.conv2d(wide, kernels, groups=3 * len(k)).view(-1, 3, h, w)
    k = np.nonzero(d['bonnet'])[0] if codes is not None else ()
    if len(k):                                                # bonnet or dashboard at the lower edge
        top, middle, arch = (on(device, d[name][k]).view(-1, 1, 1) for name in ('top', 'middle', 'arch'))
        edge = h * top + (torch.arange(w, device=device) / w - middle) ** 2 * arch
        mask = torch.arange(h, device=device)[:, None] >= edge
        s0, s1 = on(device, d['shine'][k]).view(-1, 2, 1, 1, 1).unbind(1)
        shade = on(device, d['shade'][k]).view(-1, 3, 1, 1) * (s0 + (s1 - s0) * (down + 1) / 2)
        k = on(device, k)
        x[k] = torch.where(mask[:, None], 0.9 * shade + 0.1 * x[k], x[k])
        codes[k] = torch.where(mask[:, ::2, ::2], OTHER, codes[k])
    x = torch.where(full('noisy'), x + torch.randn_like(x) * full('noise'), x).clamp(0, 255)
    x = torch.where(on(device, d['dark'] & (d['brighten'] < 0.6) | d['again']).view(-1, 1, 1, 1), power(x, full('lift')), x)
    k = np.nonzero(d['packed'])[0]
    if len(k):
        q = on(device, d['quality'][k]).float()
        k = on(device, k)
        x[k] = packed(x[k], q)
    return x


# ---------------------------------------------------------------- scene

TABLES = {}


def table(device, name):
    if (device, name) not in TABLES:
        TABLES[device, name] = on(device, getattr(scene_data, name))
    return TABLES[device, name]


def cells(codes, pick):
    """scene_data.cells for a batch: four samples of a cell to one, thin things first."""
    q = torch.stack((codes[:, ::2, ::2], codes[:, ::2, 1::2], codes[:, 1::2, ::2], codes[:, 1::2, 1::2]), 1)
    first = table(codes.device, 'PRIORITY')[q.long()].long() * 4 + torch.tensor([3, 2, 1, 0], device=codes.device).view(1, 4, 1, 1)
    thin = first.amax(1, keepdim=True) > 3
    at = torch.where(thin, first.argmax(1, keepdim=True), pick.view(-1, 1, 1, 1))
    return q.gather(1, at)[:, 0]


def road_border(codes):
    grown = lambda m: F.max_pool2d(m[:, None].float(), 3, 1, 1)[:, 0] > 0            # noqa: E731
    road, beside = (table(codes.device, name)[codes.long()] > 0 for name in ('ROADWAY', 'BESIDE'))
    return grown(road) & beside | grown(beside) & road


def distances(points, place, flip, focal, width, height):
    """scene_data.distances for a batch. points [N, M, 3]: u, v, metres (0 = none) in the stored picture, place [N, 2, 3]."""
    n = len(points)
    at = torch.cat((points[..., :2], torch.ones_like(points[..., :1])), -1) @ place.transpose(1, 2)
    u = torch.where(flip[:, None], width - 1 - at[..., 0], at[..., 0])
    c, r = torch.floor((u + .5) / 4).long(), torch.floor((at[..., 1] + .5) / 4).long()
    w, h = width // 4, height // 4
    ok = (c >= 0) & (r >= 0) & (c < w) & (r < h) & (points[..., 2] > 0)
    field = torch.full((n, w * h + 1), torch.inf, device=points.device)
    field.scatter_reduce_(1, torch.where(ok, r * w + c, w * h), torch.where(ok, points[..., 2], torch.inf), 'amin')
    field = field[:, :-1].view(n, h, w)
    return torch.where(field < torch.inf, torch.log(field * (scene_data.FAR_FOCAL / focal[:, None, None])), 0.0)


def draw_scene_views(rng, focal, horizon, stored_width, width, height):
    """The random numbers of scene_data.sample: matrices [N, 2, 3] from the stored picture to the view, and the rest."""
    n = len(focal)
    wide = width / 640                                        # the ranges are those for 640 pixels
    new = np.exp(rng.uniform(np.log(385), np.log(900), n)) * wide
    s = new / focal
    room = np.maximum(0.0, stored_width * s - width) / 2
    u, v = width / 2 + rng.uniform(-1, 1, n) * (room + 30 * wide), height * rng.uniform(0.32, 0.62, n)
    roll = rng.normal(0, 0.025, n)
    c, q, x0 = np.cos(roll), np.sin(roll), (stored_width - 1) / 2
    place = np.stack([np.stack([s * c, -s * q, u - s * (c * x0 - q * horizon)], 1), np.stack([s * q, s * c, v - s * (q * x0 + c * horizon)], 1)], 1)
    return place, s, new, rng.random(n) < 0.5, rng.integers(0, 4, n)


def scene_batch(rng, pool, slots, width=640, height=384):
    """Pictures, codes, border and distances for train_scene.loss_of and loss_far."""
    device, n = pool['picture'].device, len(slots)
    place, scale, new, flip, pick = draw_scene_views(rng, pool.known['focal'][slots], pool.known['horizon'][slots], pool['picture'].shape[2], width, height)
    changes = draw_changes(rng, n, height, width, True)
    back = inverse(place)
    x = seen(pool['picture'], slots, on(device, np.float32(flipped(back, flip, width))), scale, width, height)
    # Labels: two samples per cell and direction, at the places scene_data.view takes them from.
    half = place / 2
    half[:, :, 2] -= 0.25
    at = on(device, slots)
    codes = nearest(pool['codes'][at], pool['rows'][at], on(device, np.float32(flipped(inverse(half), flip, width // 2))), width // 2, height // 2)
    far = distances(pool['points'][at], on(device, np.float32(place)), on(device, flip), on(device, np.float32(new)), width, height)
    x = change(x, changes, codes)
    codes = cells(codes, on(device, pick))
    return x, codes, road_border(codes), far


# ---------------------------------------------------------------- facing

def draw_cut_outs(rng, rows, sizes, side, room):
    """The random numbers of facing_data.sample. rows: as in facing_data.Cuts, sizes [N, 2]: width and height of the stored cut-out."""
    n = len(rows)
    flip, box, heading = rng.random(n) < 0.5, rows[:, 7:11].copy(), rows[:, 3].copy()
    box[flip, 0], box[flip, 2] = sizes[flip, 0] - box[flip, 2], sizes[flip, 0] - box[flip, 0]
    heading[flip] *= -1
    angle = np.where(rng.random(n) < 0.5, rng.normal(0, 2.0, n), 0.0)                # tilt of the phone and of the road
    middle = (box[:, :2] + box[:, 2:]) / 2
    a, b = np.cos(np.radians(angle)), np.sin(np.radians(angle))
    turn = np.stack([np.stack([a, b, (1 - a) * middle[:, 0] - b * middle[:, 1]], 1), np.stack([-b, a, b * middle[:, 0] + (1 - a) * middle[:, 1]], 1)], 1)
    around = np.tile(box[:, 2:] - box[:, :2], 2)
    box = box + rng.normal(0, 0.045, (n, 4)) * around + np.tile(rng.normal(0, 0.03, (n, 2)), 2) * around
    longest = around.max(1)
    reduced = np.where(rng.random(n) < 0.5, np.exp(rng.uniform(np.log(np.minimum(1.0, 14 / longest)), 0)), 1.0)
    return flip, turn, box, heading, reduced


def cut_outs(pictures, sizes, flip, turn, box, reduced, side, room):
    """facing_data.cut_out after turning, for a batch. pictures [N, H, W, 3] (bytes), the cut-out lies in the upper left corner."""
    device, n, edge = pictures.device, len(sizes), pictures.shape[1]
    sizes = np.asarray(sizes)
    half = room * np.maximum(box[:, 2] - box[:, 0], box[:, 3] - box[:, 1]) / 2
    centre = (box[:, :2] + box[:, 2:]) / 2
    lo = np.maximum(0, np.rint(centre - half[:, None])).astype(int)
    hi = np.maximum(np.minimum(sizes, np.rint(centre + half[:, None]).astype(int)), lo + 2)
    lo = np.minimum(lo, edge - 2)
    part = np.minimum(hi, edge) - lo
    k = side / part.max(1)
    small = np.where((reduced < 1)[:, None], np.maximum(1, np.rint(part * reduced[:, None])), part)
    final = np.clip(np.rint(small * (k / np.where(reduced < 1, reduced, 1.0))[:, None]), 2, side)
    small = np.minimum(small, np.where((reduced < 1)[:, None], np.maximum(final, 1), final))
    t = lambda v: on(device, np.float32(v))                                          # noqa: E731

    def sampled(source, x, y):
        """Bilinear at the places x, y [N, h, w] in pixels."""
        at = torch.stack(((2 * x + 1) / source.shape[3] - 1, (2 * y + 1) / source.shape[2] - 1), -1)
        return F.grid_sample(source, at, mode='bilinear', padding_mode='border', align_corners=False)

    grid = torch.arange(edge, device=device, dtype=torch.float32)
    gy, gx = torch.meshgrid(grid, grid, indexing='ij')
    at = torch.stack((gx, gy, torch.ones_like(gx)), -1).view(1, -1, 3) @ t(inverse(turn)).transpose(1, 2)
    w, h = t(sizes).unbind(1)
    x, y = torch.minimum(at[..., 0].clamp(min=0), w[:, None] - 1), torch.minimum(at[..., 1].clamp(min=0), h[:, None] - 1)
    x = torch.where(on(device, flip)[:, None], w[:, None] - 1 - x, x)
    turned = sampled(pictures.permute(0, 3, 1, 2).float(), x.view(n, edge, edge), y.view(n, edge, edge))
    # Mean over every pixel of the reduced picture, from sums over rectangles: exact for every scale.
    total = F.pad(turned.double(), (1, 0, 1, 0)).cumsum(2).cumsum(3)
    steps = torch.arange(edge + 1, device=device, dtype=torch.float64)

    def borders(axis):
        e = on(device, lo[:, axis])[:, None] + on(device, part[:, axis])[:, None] * torch.minimum(steps / on(device, small[:, axis])[:, None], torch.ones((), device=device))
        i = e.floor().long().clamp(max=edge - 1)
        return i, e - i

    for axis, dim in ((0, 3), (1, 2)):
        i, f = borders(axis)
        shape = (n, 1, 1, -1) if dim == 3 else (n, 1, -1, 1)
        full = (-1, 3, total.shape[2], -1) if dim == 3 else (-1, 3, -1, total.shape[3])
        i, f = i.view(shape).expand(full), f.view(shape)
        total = total.gather(dim, i) * (1 - f) + total.gather(dim, i + 1) * f
    mean = total.diff(dim=2).diff(dim=3).float() / t((part / small).prod(1)).view(-1, 1, 1, 1)
    grid = torch.arange(side, device=device, dtype=torch.float32)
    x, y = (torch.minimum(((grid + .5) * t(small[:, a] / final[:, a])[:, None] - .5).clamp(min=0), t(small[:, a])[:, None] - 1) for a in (0, 1))
    out = sampled(mean, x[:, None].expand(n, side, side), y[:, :, None].expand(n, side, side))
    inside = (grid[None] < t(final[:, 0])[:, None])[:, None] & (grid[None] < t(final[:, 1])[:, None])[:, :, None]
    return torch.where(inside[:, None], out, GREY)
