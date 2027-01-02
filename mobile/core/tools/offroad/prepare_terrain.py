#!/usr/bin/env python3
"""Turns a recorded drive into what tests/offroad/test_terrain_drives.cpp reads.

    prepare_terrain.py looks  DRIVE OUT --tool terrain_looks --network ground_small.tflite [--from S --to S]
    prepare_terrain.py points DRIVE OUT [--poses track.csv] [--ground 120 --lens-height M] [--from S --to S]

DRIVE: folder with cam0/000000.jpg ..., frames.csv (t), camera.json, truth_pose.csv. OUT: a folder; nothing of it goes into the repository.

looks:  looks.bin, the depth of the network for every second key picture (2.5 per second)
points: poses.csv   t, lens x y z (level axes, z down), turn w x y z (body to level), speed x y z (body axes), true lens height up
        points.csv  t, u, v, depth, sigma: what SLAM would know about that picture: corners followed through the last two seconds and
                    placed with the poses. Only what was known at that moment, nothing from later pictures.
        camera.csv  width, height, fx, fy, cx, cy, turn x y z (camera against body), lens height over the ground, its spread

Without --poses the true poses are used (the drive needs true turns). With it a track of the odometry: t, x, y, z, qw, qx, qy, qz, and
after them the true place north, east, down, all of the point `p_truth_imu_m` of camera.json. A key picture is taken every 0.2 s.
With --ground at least so many corners are kept on the ground 3 to 20 m ahead, in finer cells than elsewhere.

The test looks in MILES_OFFROAD/terrain for: hill, hill_ground (--from 5, the second one with --ground 120 --lens-height 1.6),
hill_odometry (with --poses), quarry, quarry_ground (--from 200 --to 400, with --poses, --ground 120 --lens-height 0.86) and, only when it
is called with "end", for quarry_end and quarry_end_ground (--from 400 --to 516).
"""
import argparse
import json
import struct
import subprocess
from pathlib import Path

import cv2
import numpy as np
from scipy.spatial.transform import Rotation, Slerp

KEY = 0.2                          # seconds between key pictures
AXES = np.array([[0, 1, 0], [0, 0, 1], [1, 0, 0.]])      # body (ahead, right, down) -> camera (right, down, ahead)
LK = dict(winSize=(15, 15), maxLevel=3, criteria=(3, 20, .02))
cv2.setNumThreads(1)


class Drive:
    def __init__(self, folder):
        self.folder = Path(folder)
        self.t = np.loadtxt(self.folder/'frames.csv', skiprows=1)
        c = self.camera = json.loads((self.folder/'camera.json').read_text())
        if np.any(c['dist']):
            raise SystemExit('pictures with distortion: straighten them first')
        self.size, self.focal, self.middle = (c['width'], c['height']), c['fx'], (c['cx'], c['cy'])
        self.turn = np.array(c['R_cam_imu'], float)@AXES.T       # camera against body, camera axes
        self.lens = -np.array(c['R_cam_imu'], float).T@np.array(c['t_cam_imu_m'], float)
        self.mask = np.full((c['height'], c['width']), 255, np.uint8)
        if 'vehicle_mask' in c:
            cv2.fillPoly(self.mask, [np.array(c['vehicle_mask']['polygon'])], 0)

    def picture(self, i, colour=False):
        return cv2.imread(str(self.folder/f'cam0/{i:06d}.jpg'), 1 if colour else 0)

    def keys(self, begin, end):
        """Numbers of the key pictures. The same for looks and points."""
        out, last = [], -1e9
        for i, t in enumerate(self.t):
            if begin <= t <= end and t - last > KEY - 0.02:
                out.append(i)
                last = t
        return out


class Poses:
    """Lens and turn (body to level, z down) at any time; `up`: the true height of the lens."""
    def __init__(self, drive, track):
        truth = np.loadtxt(drive.folder/'truth_pose.csv', delimiter=',', skiprows=1)
        truth_point = np.array(drive.camera['truth']['p_truth_imu_m'], float)
        if track is None:
            level = np.array([[0, 1, 0], [1, 0, 0], [0, 0, -1.]])          # east north up -> north east down
            self.t = truth[:, 0]
            turn = level@Rotation.from_quat(truth[:, [8, 9, 10, 7]]).as_matrix()
            place = truth[:, 4:7]@level.T + turn@(drive.lens - truth_point)
            self.true_up = -place[:, 2]
        else:
            data = np.loadtxt(track, delimiter=',', skiprows=1)
            self.t = data[:, 0]
            turn = Rotation.from_quat(data[:, [5, 6, 7, 4]]).as_matrix()
            place = data[:, 1:4] + turn@(drive.lens - truth_point)          # the track is that of the point whose truth is known
            self.true_up = -(data[:, 10] + (turn@(drive.lens - truth_point))[:, 2])
        self.place = place
        self.slerp = Slerp(self.t, Rotation.from_matrix(turn))

    def at(self, t):
        t = float(np.clip(t, self.t[0], self.t[-1]))
        return np.array([np.interp(t, self.t, self.place[:, k]) for k in range(3)]), self.slerp(t).as_matrix()

    def up(self, t):
        return float(np.interp(t, self.t, self.true_up))


def looks(a):
    d = Drive(a.drive)
    horizon = d.middle[1] + d.focal*d.turn[1, 2]/d.turn[2, 2]               # from the mounting, as the app has it
    tool = subprocess.Popen([a.tool, a.network, str(d.size[0]), str(d.size[1]), f'{horizon:.1f}', str(Path(a.out)/'looks.bin')], stdin=subprocess.PIPE)
    for i in d.keys(a.begin, a.end)[::2]:
        tool.stdin.write(struct.pack('<d', d.t[i]) + d.picture(i, True)[:, :, ::-1].tobytes())
    tool.stdin.close()
    raise SystemExit(tool.wait())


def corners(picture, mask, have, cell=40, most=150, least=1e-5):
    """The best corner of each cell that has none yet."""
    e = cv2.cornerMinEigenVal(cv2.GaussianBlur(picture, (3, 3), 0), 5)*(mask > 0)
    e[:10] = e[-10:] = 0
    e[:, :10] = e[:, -10:] = 0
    used = {(int(y)//cell, int(x)//cell) for x, y in have}
    found = []
    for r in range(0, picture.shape[0] - cell//2, cell):
        for c in range(0, picture.shape[1] - cell//2, cell):
            if (r//cell, c//cell) in used:
                continue
            part = e[r:r + cell, c:c + cell]
            k = int(part.argmax())
            if part.flat[k] > least:
                found.append((part.flat[k], c + k % part.shape[1], r + k//part.shape[1]))
    found.sort(reverse=True)
    return np.array([[x, y] for _, x, y in found[:max(0, most - len(have))]], np.float32).reshape(-1, 2)


def ahead_mask(d, turn, lens_height):
    """Where flat ground 3 to 20 m ahead would be in the picture."""
    down = turn.T@[0, 0, 1.]
    u, v = np.meshgrid(np.arange(d.size[0]), np.arange(d.size[1]))
    fall = (u - d.middle[0])/d.focal*down[0] + (v - d.middle[1])/d.focal*down[1] + down[2]
    z = lens_height/np.maximum(fall, 1e-6)
    return np.where((z > 3) & (z < 20) & (abs(u - d.middle[0])*z/d.focal < 6), d.mask, 0).astype(np.uint8)


def follow(d, a, b, p, turn):
    """Corners p of picture a in picture b: there and back again. `turn`: of the camera from a to b, for the first guess."""
    k = np.array([[d.focal, 0, d.middle[0]], [0, d.focal, d.middle[1]], [0, 0, 1.]])
    h = np.c_[p, np.ones(len(p))]@np.linalg.inv(k).T@turn.T@k.T
    guess = (h[:, :2]/h[:, 2:]).astype(np.float32).reshape(-1, 1, 2)
    p = p.astype(np.float32).reshape(-1, 1, 2)
    q, ok, _ = cv2.calcOpticalFlowPyrLK(a, b, p, guess.copy(), flags=cv2.OPTFLOW_USE_INITIAL_FLOW, **LK)
    back, ok2, _ = cv2.calcOpticalFlowPyrLK(b, a, q, p.copy(), flags=cv2.OPTFLOW_USE_INITIAL_FLOW, **LK)
    q = q.reshape(-1, 2)
    good = (ok[:, 0] & ok2[:, 0]).astype(bool) & (np.linalg.norm((back - p).reshape(-1, 2), axis=1) < 1)
    good &= (q > 8).all(1) & (q < np.array(d.size) - 9).all(1)
    inside = np.clip(q.astype(int), 0, np.array(d.size) - 1)
    return q, good & (d.mask[inside[:, 1], inside[:, 0]] > 0)


def place(seen, turns, lenses, pixel):
    """Depth in the newest camera and its sigma for many corners at once; nan = not placed.
    seen: corner x key picture x 2 in focal lengths, nan = not seen; the last key picture is now. One pixel of error each."""
    there = np.isfinite(seen[:, :, 0])
    x = np.nan_to_num(seen)
    rays = np.einsum('kij,nkj->nki', turns, np.concatenate([x, np.ones_like(x[:, :, :1])], 2))
    rays /= np.linalg.norm(rays, axis=2, keepdims=True)
    cosine = np.where(there, np.clip(np.einsum('nki,ni->nk', rays, rays[:, -1]), -1, 1), 1)
    good = (np.degrees(np.arccos(cosine.min(1))) > 0.7) & (there.sum(1) > 2)
    m = (np.eye(3) - rays[..., None]*rays[:, :, None, :])*there[..., None, None]
    at = np.linalg.solve(m.sum(1) + 1e-9*np.eye(3), np.einsum('nkij,kj->ni', m, lenses)[..., None])[..., 0]
    for _ in range(3):
        p = np.einsum('kji,nkj->nki', turns, at[:, None] - lenses)
        good &= np.where(there, p[:, :, 2], 1).min(1) > 0.3
        z = np.maximum(p[:, :, 2:], 0.1)
        e = (p[:, :, :2]/z - x)/pixel
        j = np.zeros((*e.shape, 3))
        j[:, :, 0, 0] = j[:, :, 1, 1] = 1
        j[:, :, :, 2] = -p[:, :, :2]/z
        j = np.einsum('nkij,klj->nkil', j, turns)/z[..., None]/pixel
        w = there/(1 + np.sum(e*e, 2)/4)
        h = np.einsum('nk,nkia,nkib->nab', w, j, j)
        good &= np.isfinite(h).all((1, 2)) & (np.linalg.cond(np.nan_to_num(h) + 1e-12*np.eye(3)) < 1e12)
        h[~good], e[~good] = np.eye(3), 0          # not placed anyway: only to be able to go on
        at = at - np.linalg.solve(h, np.einsum('nk,nkia,nki->na', w, j, e)[..., None])[..., 0]
    rest = np.linalg.norm(e, axis=2)*there
    good &= (rest.sum(1)/np.maximum(there.sum(1), 1) < 4) & (rest.max(1) < 8)
    ahead = turns[-1][:, 2]
    depth = (at - lenses[-1])@ahead
    sigma = np.sqrt(np.einsum('i,nij,j->n', ahead, np.linalg.inv(h), ahead))*np.maximum(1, np.sqrt(np.sum(rest**2, 1)/np.maximum(there.sum(1), 1)))
    good &= (depth > 0.5) & (depth < 200)
    return np.where(good, depth, np.nan), np.where(good, sigma, np.nan)


def height(rays, depth, turn):
    """Lens over a plane through the points 1 to 9 m ahead, robust; None if it cannot be told."""
    p = (rays*depth[:, None])@turn.T
    flat = np.array([turn[0, 2], turn[1, 2]])
    flat /= np.linalg.norm(flat)
    x, y, down = p[:, :2]@flat, p[:, :2]@[-flat[1], flat[0]], p[:, 2]
    use = (x > 1) & (x < 9) & (abs(y) < 3)
    if use.sum() < 8:
        return None
    m, w = np.c_[x[use], y[use], np.ones(use.sum())], np.ones(use.sum())
    for _ in range(10):
        c = np.linalg.solve((m*w[:, None]).T@m + np.diag([.05, .2, 0]), (m*w[:, None]).T@down[use])
        w = 1/(1 + ((down[use] - m@c)/.1)**2)
    return c[2]/np.sqrt(1 + c[0]**2 + c[1]**2)


def points(a):
    d = Drive(a.drive)
    poses = Poses(d, a.poses)
    keys = [i for i in d.keys(a.begin, a.end) if poses.t[0] - 0.05 < d.t[i] < poses.t[-1] + 0.05]       # the same ones as in looks()
    camera = lambda t: (lambda c, r: (r@AXES.T@d.turn.T, c, r))(*poses.at(t))
    px, seen, before, heights, rows, lines = np.zeros((0, 2), np.float32), np.zeros((0, a.sights, 2)), None, [], [], []
    turns, lenses = np.tile(np.eye(3), (a.sights, 1, 1)), np.zeros((a.sights, 3))
    wanted = set(keys)
    for i in range(keys[0], keys[-1] + 1):
        now, turn_lens = d.picture(i), camera(d.t[i])
        if before is not None and len(px):
            px, ok = follow(d, before[0], now, px, turn_lens[0].T@before[1][0])
            px, seen = px[ok], seen[ok]
        before = (now, turn_lens)
        if i not in wanted:
            continue
        new = corners(now, d.mask, px)
        if a.ground:
            band = ahead_mask(d, turn_lens[0], a.lens_height)
            have = np.r_[px, new]
            there = have[band[have[:, 1].astype(int), have[:, 0].astype(int)] > 0]
            new = np.r_[new, corners(now, band, there, 16, a.ground, 1e-6)]
        px = np.r_[px, new].astype(np.float32)
        seen = np.roll(np.r_[seen, np.full((len(new), a.sights, 2), np.nan)], -1, 1)
        seen[:, -1] = (px - d.middle)/d.focal
        turns, lenses = np.roll(turns, -1, 0), np.roll(lenses, -1, 0)
        turns[-1], lenses[-1] = turn_lens[0], turn_lens[1]
        depth, sigma = place(seen, turns, lenses, 1/d.focal)
        known = np.c_[px, depth, sigma][np.isfinite(depth)]
        good = known[known[:, 3] < 0.1*known[:, 2]]
        h = height(np.c_[(good[:, :2] - d.middle)/d.focal, np.ones(len(good))], good[:, 2], turn_lens[0]) if len(good) else None
        if h:
            heights.append(h)
        lines += [(d.t[i], *k) for k in known[known[:, 3] < 0.3*known[:, 2]]]
        t = d.t[i]
        speed = turn_lens[2].T@(poses.at(t + 0.05)[0] - poses.at(t - 0.05)[0])/max(1e-3, min(t + 0.05, poses.t[-1]) - max(t - 0.05, poses.t[0]))
        q = Rotation.from_matrix(turn_lens[2]).as_quat()
        rows.append((t, *turn_lens[1], q[3], q[0], q[1], q[2], *speed, poses.up(t)))
    out = Path(a.out)
    h = np.array(heights)
    middle = np.median(h)
    spread = np.percentile(abs(h - middle), 68)
    for part in np.array_split(h, 6):
        print(f'  lens height {np.median(part):.2f} m', end='')
    print(f'\n{d.folder.name}: {len(rows)} key pictures, {len(lines)/len(rows):.0f} known points each, lens height {middle:.3f} +- {spread:.3f} m')
    np.savetxt(out/'poses.csv', rows, '%.6f', ',', header='t,x,y,z,qw,qx,qy,qz,vx,vy,vz,true_up', comments='')
    np.savetxt(out/'points.csv', lines, '%.5f', ',', header='t,u,v,depth,sigma', comments='')
    turn = Rotation.from_matrix(d.turn).as_rotvec()
    np.savetxt(out/'camera.csv', [(*d.size, d.focal, d.focal, *d.middle, *turn, middle, spread)], '%.6f', ',',
               header='width,height,fx,fy,cx,cy,turn_x,turn_y,turn_z,lens_height,spread', comments='')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('what', choices=('looks', 'points'))
    p.add_argument('drive')
    p.add_argument('out')
    p.add_argument('--tool')
    p.add_argument('--network')
    p.add_argument('--poses')
    p.add_argument('--ground', type=int, default=0, help='at least so many corners on the ground 3 to 20 m ahead, in finer cells')
    p.add_argument('--lens-height', type=float, default=1.3, help='only for --ground [m]')
    p.add_argument('--sights', type=int, default=10, help='key pictures that place a point: 10 = 2 s, the window of the estimator')
    p.add_argument('--from', dest='begin', type=float, default=-1e18)
    p.add_argument('--to', dest='end', type=float, default=1e18)
    a = p.parse_args()
    Path(a.out).mkdir(parents=True, exist_ok=True)
    looks(a) if a.what == 'looks' else points(a)
