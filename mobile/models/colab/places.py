"""Where everything lies. `work` is the disk of the machine, gone after the session; `drive` stays."""
import os

import paths

# Held back from the training, to measure with: city by day; country roads in dull, wet weather.
CHECK_CITY, CHECK_COUNTRY = '20180810_142822', '20181204_170238'
WITHOUT = dict(scene=(CHECK_CITY, CHECK_COUNTRY), scene_large=(CHECK_CITY, CHECK_COUNTRY), facing=(CHECK_CITY,), facing_panda=(CHECK_CITY,),
               users=(CHECK_CITY,))
YOLOX = 'https://github.com/Megvii-BaseDetection/YOLOX/releases/download/0.1.1rc0/'
START = {'yolox_s.pth': 'f55ded7181e1b0c13285c56e7790b8f0e8f8db590fe4edb37f0b7f345c913a30',          # file: checksum
         'yolox_m.pth': '60076992b32da82951c90cfa7bd6ab70eba9eda243e08b940a396f60ac2d19b6'}
START_NIGHT = {'yolox_s.pth': START['yolox_s.pth'],
               'yolox_tiny.pth': '9de513de589ac98bb92d3bca53b5af7b9acfa9b0bacb831f7999d0f7afaee8f0',
               'yolox_x.pth': '5652330b6ae860043f091b8f550a60c10e1129f416edfdb65c259be6caf355cf'}
FILES = os.path.join(paths.HERE, 'a2d2_files.json')
BY_EYE = os.path.join(paths.HERE, 'lights_by_eye.json')
NOT_STORED = 4                                                # exit code of train.py: finished, but the Drive takes no files


class Places:
    def __init__(self, work, drive=None):
        self.work, self.drive = os.path.abspath(work), os.path.abspath(drive or work + '/drive')
        w = self.work
        self.a2d2, self.fine, self.codes, self.comma = w + '/a2d2', w + '/fine', w + '/codes', w + '/comma'
        self.lights, self.out, self.logs = w + '/lights.json', w + '/out', w + '/logs'
        self.weights, self.larger = w + '/yolox_s.pth', w + '/yolox_m.pth'
        self.tiny, self.largest, self.pictures, self.marks = w + '/yolox_tiny.pth', w + '/yolox_x.pth', w + '/pictures', w + '/marks.json'
        self.a2d2_cuts, self.panda_cuts = w + '/cuts.npz', w + '/cuts_panda.npz'
        self.status = w + '/prepare.json'
        self.states, self.finished, self.prepared = (f'{self.drive}/{n}' for n in ('states', 'finished', 'prepared'))
        for folder in (w, self.out, self.logs):
            os.makedirs(folder, exist_ok=True)
