#!/usr/bin/env python3
"""Turns one comma2k19 drive into the plain files used by drive_test and evaluate.py.

usage: prepare_drive.py <comma2k19 segment folder> <output folder>

Axes of the inertial samples: x forward, y right, z down. Truth comes from the car's
radar and speed sensors and from the survey-grade positions of the data set.
"""
import os
import sys

import numpy as np


def load(folder, name):
    p = os.path.join(folder, name)
    return np.load(p) if os.path.exists(p) else np.zeros((0,))


def rotation(q):
    w, x, y, z = q.T
    return np.stack([
        np.stack([w*w+x*x-y*y-z*z, 2*(x*y+w*z), 2*(x*z-w*y)], -1),
        np.stack([2*(x*y-w*z), w*w-x*x+y*y-z*z, 2*(y*z+w*x)], -1),
        np.stack([2*(x*z+w*y), 2*(y*z-w*x), w*w-x*x-y*y+z*z], -1)], 1)


def geodetic(p):
    a, f = 6378137.0, 1/298.257223563
    e2 = f*(2-f)
    lon, r = np.arctan2(p[:, 1], p[:, 0]), np.hypot(p[:, 0], p[:, 1])
    lat = np.arctan2(p[:, 2], r*(1-e2))
    for _ in range(6):
        n = a/np.sqrt(1-e2*np.sin(lat)**2)
        alt = r/np.cos(lat)-n
        lat = np.arctan2(p[:, 2], r*(1-e2*n/(n+alt)))
    return lat, lon, alt


def write(path, header, *columns):
    np.savetxt(path, np.column_stack(columns), delimiter=',', header=header, comments='', fmt='%.7f')


def main(src, dst):
    os.makedirs(dst, exist_ok=True)
    log, pose = os.path.join(src, 'processed_log'), os.path.join(src, 'global_pose')
    link = os.path.join(dst, 'video.hevc')
    if not os.path.lexists(link):
        os.symlink(os.path.abspath(os.path.join(src, 'video.hevc')), link)

    t = load(pose, 'frame_times')
    write(f'{dst}/frames.csv', 't', t)
    at, a = load(log, 'IMU/accelerometer/t'), load(log, 'IMU/accelerometer/value')
    gt, g = load(log, 'IMU/gyro/t'), load(log, 'IMU/gyro/value')
    ok = np.concatenate([[True], np.diff(gt) > 0])
    gt, g = gt[ok], g[ok]
    write(f'{dst}/imu.csv', 't,ax,ay,az,gx,gy,gz', at, a, *[np.interp(at, gt, g[:, i]) for i in range(3)])

    # One fix per second like a phone delivers. The data set stores no accuracy: 5 m, 0.5 m/s.
    ft, f = load(log, 'GNSS/live_gnss_ublox/t'), load(log, 'GNSS/live_gnss_ublox/value')
    if f.size == 0:
        ft, f = load(log, 'GNSS/live_gnss_qcom/t'), load(log, 'GNSS/live_gnss_qcom/value')
    if f.size:
        keep, last = [], -9.0
        for i, x in enumerate(ft):
            if x-last > 0.95:
                keep.append(i)
                last = x
        ft, f = ft[keep], f[keep]
        n = np.ones(len(ft))
        write(f'{dst}/gps.csv', 't,lat,lon,speed,altitude,heading,accuracy,speed_accuracy',
              ft, f[:, 0], f[:, 1], f[:, 2], f[:, 4], np.radians(f[:, 5]), 5*n, 0.5*n)
    else:
        open(f'{dst}/gps.csv', 'w').write('t\n')

    st, s = load(log, 'CAN/speed/t'), load(log, 'CAN/speed/value')
    write(f'{dst}/truth_speed.csv', 't,speed', st, s[:, 0])
    rt, r = load(log, 'CAN/radar/t'), load(log, 'CAN/radar/value')
    if r.size:
        write(f'{dst}/truth_radar.csv', 't,ahead,right,relative_speed,address,new', rt, r[:, 0], -r[:, 1], r[:, 2], r[:, 5], r[:, 6])

    # Camera direction relative to the movement, and height profile for the gradient.
    v = np.einsum('nij,nj->ni', rotation(load(pose, 'frame_orientations')), load(pose, 'frame_velocities'))
    fast = np.linalg.norm(v, axis=1) > 5
    pitch, yaw = np.where(fast, np.arctan2(-v[:, 2], v[:, 0]), np.nan), np.where(fast, np.arctan2(-v[:, 1], v[:, 0]), np.nan)
    _, _, alt = geodetic(load(pose, 'frame_positions'))
    write(f'{dst}/truth_pose.csv', 't,pitch,yaw,altitude', t, pitch, yaw, alt)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
