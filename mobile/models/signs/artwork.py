"""Pictures of traffic signs used to compose training scenes.

Two sources are mixed: the official German artwork (SVG files, see README.md)
and signs drawn here with other fonts, proportions and materials, so that the network
learns the design rules and not single files. Every piece is an RGBA picture plus a label.
"""
import math
import os
import random
import re

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

VALUES = [5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130]
LIMIT, END_LIMIT, END_ALL, OTHER = range(4)
PLATES = ['none', 'wet', 'others', 'time', 'info']   # 'others' = meant for lorries, side roads ... but not for us
SIZE = 256             # of a drawing
LARGEST = 160          # of the copies used for pasting


class Art:
    """rgba: uint8 picture, kind/value: label, ignore: neither good nor bad for the finder.

    disc: centre x, centre y and diameter of the round part, as shares of the picture width.
    """

    def __init__(self, rgba, kind=OTHER, value=0, ignore=False, led=False, name=''):
        self.rgba, self.kind, self.value = rgba, kind, value
        self.ignore, self.led, self.name = ignore, led, name
        self.disc = (0.5, 0.5, 1.0)
        self.levels = None

    def prepare(self):
        """Smaller and smaller copies with colours multiplied by the alpha channel, for quick pasting."""
        if self.levels is None:
            h, w = self.rgba.shape[:2]
            a = self.rgba[..., 3:].astype(np.float32) / 255
            m = np.concatenate([self.rgba[..., :3] * a, a * 255], 2)
            size = LARGEST, max(1, round(h * LARGEST / w))
            self.levels = [np.rint(cv2.resize(m, size, interpolation=cv2.INTER_AREA)).astype(np.uint8)]
            self.rgba = cv2.resize(self.rgba, size, interpolation=cv2.INTER_AREA)       # hundreds are kept in memory
            while self.levels[-1].shape[1] > 20:
                m = self.levels[-1]
                self.levels.append(cv2.resize(m, (m.shape[1] // 2, max(1, m.shape[0] // 2)), interpolation=cv2.INTER_AREA))
        return self


def disc(d, r, fill, c=SIZE / 2):
    d.ellipse([c - r, c - r, c + r, c + r], fill=fill)


class Painter:
    def __init__(self, font_dir, rng):
        self.rng = rng
        self.fonts = {}
        for f in sorted(os.listdir(font_dir)):
            if f.endswith(('.ttf', '.otf')):
                self.fonts[f] = os.path.join(font_dir, f)
        self.din = [f for f in self.fonts if 'D-DIN' in f and 'Exp' not in f]
        self.cache = {}

    def font(self, name, size):
        key = (name, size)
        if key not in self.cache:
            f = ImageFont.truetype(self.fonts[name], size)
            try:
                f.set_variation_by_axes([{'Weight': 650, 'Width': 90}.get(a['name'].decode() if isinstance(a['name'], bytes)
                                                                         else a['name'], a['default']) for a in f.get_variation_axes()])
            except OSError:
                pass
            self.cache[key] = f
        return self.cache[key]

    def pick_font(self, din_share=0.6):
        return self.rng.choice(self.din) if self.rng.random() < din_share else self.rng.choice(sorted(self.fonts))

    def text(self, picture, text, box, fill, font=None, bold=0):
        """Text scaled to fill `box` (x0, y0, x1, y1), keeping at least 60 % of its natural width."""
        font = self.font(font or self.pick_font(), 160)
        x0, y0, x1, y1 = font.getbbox(text)
        glyph = Image.new('L', (x1 - x0 + 8, y1 - y0 + 8), 0)
        ImageDraw.Draw(glyph).text((4 - x0, 4 - y0), text, font=font, fill=255, stroke_width=bold)
        bw, bh = box[2] - box[0], box[3] - box[1]
        s = min(bh / glyph.height, bw / (0.6 * glyph.width))
        w, h = max(1, round(min(bw, s * glyph.width))), max(1, round(s * glyph.height))
        glyph = glyph.resize((w, h), Image.LANCZOS)
        picture.paste(Image.new('RGBA', (w, h), fill), (round((box[0] + box[2] - w) / 2), round((box[1] + box[3] - h) / 2)), glyph)

    # -- signs ---------------------------------------------------------------------------
    def ring(self, ground=None, red=None, rim=None):
        """Empty red-ringed disc; returns picture and inner radius."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        red = red or (r.randint(165, 225), r.randint(8, 45), r.randint(15, 50), 255)
        ground = ground or ((255, 255, 255, 255) if r.random() < 0.95 else (255, r.randint(190, 235), r.randint(0, 70), 255))
        outer = SIZE / 2 - 1
        disc(d, outer, rim or (255, 255, 255, 255))
        outer -= r.choice([0, 0, r.uniform(3, 7)])
        disc(d, outer, red)
        inner = outer * r.uniform(0.70, 0.82)
        disc(d, inner, ground)
        return p, inner

    def number(self, p, inner, text, fill=(10, 10, 12, 255), font=None):
        r = self.rng
        n = len(text)
        w = inner * (r.uniform(1.5, 1.72) if n >= 3 else r.uniform(1.25, 1.5) if n == 2 else r.uniform(0.55, 0.75))
        h = inner * (r.uniform(0.78, 1.1) if n >= 3 else r.uniform(0.95, 1.3))
        c = SIZE / 2
        font = font or self.pick_font()
        bold = r.randint(0, 2 if 'Bold' in font else 7)        # traffic digits are heavier than the regular fonts
        self.text(p, text, (c - w / 2, c - h / 2, c + w / 2, c + h / 2), fill, font, bold)

    def limit(self, value):
        p, inner = self.ring()
        if self.rng.random() < 0.05 and value < 100:           # until 1970 "km" stood behind the number
            c, font = SIZE / 2, self.pick_font()
            self.text(p, str(value), (c - 0.75 * inner, c - 0.5 * inner, c + 0.4 * inner, c + 0.5 * inner), (10, 10, 12, 255), font)
            self.text(p, 'km', (c + 0.45 * inner, c + 0.2 * inner, c + 0.85 * inner, c + 0.5 * inner), (10, 10, 12, 255), font)
        else:
            self.number(p, inner, str(value))
        return Art(np.array(p), LIMIT, value, name='limit')

    def led(self, text, kind, value):
        """Variable message sign: red light ring and white digits on black."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        k = r.randint(4, 34)
        black = (k, k, k + r.randint(0, 6), 255)
        if r.random() < 0.7:
            d.rectangle([0, 0, SIZE, SIZE], fill=black)
        else:
            disc(d, SIZE / 2 - 1, black)
        outer = SIZE / 2 * r.uniform(0.86, 0.97)
        disc(d, outer, (255, r.randint(20, 110), r.randint(20, 90), 255))
        inner = outer * r.uniform(0.74, 0.86)
        disc(d, inner, black)
        white = (255, 255, r.randint(200, 255), 255) if r.random() < 0.8 else (255, r.randint(200, 240), r.randint(90, 170), 255)
        self.number(p, inner, text, white)
        a = np.array(p)
        if r.random() < 0.6:                                   # single light dots
            pitch = r.choice([6, 8, 10, 12])
            y, x = np.mgrid[0:SIZE, 0:SIZE]
            dot = ((x % pitch - pitch / 2 + 0.5) ** 2 + (y % pitch - pitch / 2 + 0.5) ** 2) < (pitch * r.uniform(0.33, 0.5)) ** 2
            a[..., :3] = np.where(dot[..., None], a[..., :3], np.minimum(a[..., :3], k + 25))
        art = Art(a, kind, value, ignore=kind == OTHER, led=True, name='led')
        art.disc = (0.5, 0.5, 2 * outer / SIZE)
        return art

    def end(self, value=0):
        """End of a limit (value > 0) or of all restrictions."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c = SIZE / 2
        border = r.choice([0, r.uniform(3, 9)])
        g = r.randint(10, 60)
        disc(d, c - 1, (255, 255, 255, 255) if border == 0 or r.random() < 0.5 else (g, g, g, 255))
        if border:
            disc(d, c - 5, (g, g, g, 255))
            disc(d, c - 5 - border, (255, 255, 255, 255))
        over = r.random() < 0.6
        grey = r.randint(5, 60) if r.random() < 0.5 else r.randint(10, 170)
        if value and not over:
            self.number(p, 0.78 * c, str(value), (grey, grey, grey, 255))
        bar = Image.new('L', (SIZE, SIZE), 0)
        b = ImageDraw.Draw(bar)
        if r.random() < 0.6:                                   # five thin stripes (Germany, Austria)
            w, gap = r.uniform(5, 9), r.uniform(15, 21)
            for i in range(-2, 3):
                b.rectangle([0, c + i * gap - w / 2, SIZE, c + i * gap + w / 2], fill=255)
        else:                                                  # one wide band (France, Italy, Spain)
            w = r.uniform(24, 52)
            b.rectangle([0, c - w / 2, SIZE, c + w / 2], fill=255)
        bar = bar.rotate(r.uniform(38, 60), Image.BICUBIC)
        mask = Image.new('L', (SIZE, SIZE), 0)
        disc(ImageDraw.Draw(mask), c - 6 - border, 255)
        bar = Image.fromarray(np.minimum(np.array(bar), np.array(mask)))
        dark = r.randint(5, 60)
        p.paste(Image.new('RGBA', (SIZE, SIZE), (dark, dark, dark, 255)), (0, 0), bar)
        if value and over:
            digits = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
            self.number(digits, 0.78 * c, str(value), (grey, grey, grey, 255))
            if r.random() < 0.6:                               # the band stops short of the digits
                gap = digits.getchannel('A').filter(ImageFilter.MaxFilter(r.choice([7, 11, 15])))
                p.paste(Image.new('RGBA', (SIZE, SIZE), (255, 255, 255, 255)), (0, 0), gap)
            p.paste(digits, (0, 0), digits)
        return Art(np.array(p), END_LIMIT if value else END_ALL, value, name='end')

    def zone(self, value, end=False):
        """White rectangle "ZONE 30" with a round sign inside. The round part is what counts."""
        inner = self.end(value) if end else self.limit(value)
        r = self.rng
        h = round(SIZE * r.uniform(1.0, 1.35))
        p = Image.new('RGBA', (SIZE, h), (255, 255, 255, 255))
        s = round(SIZE * r.uniform(0.62, 0.8))
        x, y = (SIZE - s) // 2, r.randint(8, 24)
        ring = Image.fromarray(inner.rgba).resize((s, s), Image.LANCZOS)
        p.paste(ring, (x, y), ring)
        if h - y - s > 40:
            g = 150 if end else 15
            self.text(p, 'ZONE', (30, y + s + 8, SIZE - 30, min(h - 8, y + s + 60)), (g, g, g, 255))
        art = Art(np.array(p), inner.kind, inner.value, name='zone')
        art.disc = (0.5, (y + s / 2) / SIZE, s / SIZE)
        return art

    # -- look-alikes ---------------------------------------------------------------------
    def odd_text(self):
        r = self.rng
        kind = r.randrange(6)
        if kind == 0:
            return f"{r.choice([2.8, 3.5, 5.5, 7.5, 2, 3, 6, 9, 10, 12, 16, 18, 20, 24, 30, 38, 40]):g}".replace('.', ',') + r.choice(['t', ' t'])
        if kind == 1:
            return f"{r.choice([r.uniform(1.8, 4.8), r.randint(2, 4)]):.2g}".replace('.', r.choice([',', '.'])) + r.choice(['m', ' m'])
        if kind == 2:
            return f"{r.choice([50, 70, 100, 10, 12, 18])} {r.choice(['m', 'm', 't'])}"
        if kind == 3:
            return str(r.choice([1, 2, 3, 4, 6, 7, 8, 9, 12, 13, 14, 15, 16, 18, 25, 35, 45, 140, 150, 160]))
        if kind == 4:
            return r.choice(['ZOLL', 'STOP', 'TAXI', 'P', 'U', 'S', 'H', 'A', 'B', 'BUS', 'WC', '24h', 'i', 'M', '1a', '%', '-30%', '+', '3,-', 'ENDE', 'LKW'])
        return ''.join(r.choice('ABCDEFGHKLMNOPRSTUVXZ0123456789') for _ in range(r.randint(1, 4)))

    def other_ring(self):
        """Red ring with something else in it: weights, widths, letters, pictograms."""
        r = self.rng
        p, inner = self.ring()
        d = ImageDraw.Draw(p)
        c = SIZE / 2
        k = r.random()
        if k < 0.6:
            self.number(p, inner, self.odd_text())
            if r.random() < 0.3:                               # arrows of width and height signs
                a = inner * 0.2
                for s in (-1, 1):
                    if r.random() < 0.5:
                        d.polygon([(c + s * (inner - a), c), (c + s * inner, c - a * 0.7), (c + s * inner, c + a * 0.7)], fill=(0, 0, 0, 255))
                    else:
                        d.polygon([(c, c + s * (inner - a)), (c - a * 0.7, c + s * inner), (c + a * 0.7, c + s * inner)], fill=(0, 0, 0, 255))
        elif k < 0.95:
            self.pictogram(d, inner)
        return Art(np.array(p), ignore=True, name='ring')

    def pictogram(self, d, inner):
        """Dark or red blobs and bars, roughly like vehicles, arrows and figures."""
        r = self.rng
        c = SIZE / 2
        for _ in range(r.randint(1, 3)):
            col = r.choice([(10, 10, 10, 255), (10, 10, 10, 255), (200, 20, 30, 255)])
            x, y = c + r.uniform(-0.5, 0.5) * inner, c + r.uniform(-0.4, 0.4) * inner
            w, h = r.uniform(0.1, 0.45) * inner, r.uniform(0.1, 0.35) * inner
            k = r.randrange(4)
            if k == 0:
                d.rounded_rectangle([x - w, y - h, x + w, y + h], radius=min(w, h) * 0.5, fill=col)
            elif k == 1:
                d.ellipse([x - w, y - h, x + w, y + h], fill=col)
            elif k == 2:
                d.polygon([(x + r.uniform(-w, w), y + r.uniform(-h, h)) for _ in range(r.randint(3, 6))], fill=col)
            else:
                d.line([x - w, y - h, x + w, y + h], fill=col, width=round(r.uniform(0.08, 0.2) * inner))

    def black_ring(self):
        """Speed sticker of trucks, buses and trailers: black or missing ring. Never a limit for us."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c = SIZE / 2
        disc(d, c - 1, (255, 255, 255, 255) if r.random() < 0.85 else (255, 220, 40, 255))
        if r.random() < 0.8:
            g = r.randint(5, 40)
            o = c - r.choice([1, 4, 10])
            disc(d, o, (g, g, g, 255))
            disc(d, o - r.uniform(5, 20), (255, 255, 255, 255))
        self.number(p, 0.82 * c, str(r.choice([25, 40, 50, 60, 60, 62, 80, 80, 90, 100, 100, 100])))
        return Art(np.array(p), ignore=True, name='sticker')

    def coloured_disc(self):
        """Blue minimum speeds, logos and advertising."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c = SIZE / 2
        ground = r.choice([(0, 80, 170, 255), (0, 80, 170, 255), (200, 20, 30, 255), (240, 200, 0, 255), (0, 130, 60, 255),
                           tuple(r.randint(0, 255) for _ in range(3)) + (255,)])
        disc(d, c - 1, (255, 255, 255, 255))
        disc(d, c - r.uniform(1, 12), ground)
        ink = (255, 255, 255, 255) if sum(ground[:3]) < 450 else (20, 20, 20, 255)
        self.number(p, 0.85 * c, str(r.choice(VALUES)) if r.random() < 0.5 else self.odd_text(), ink)
        return Art(np.array(p), name='disc')

    def slashed(self):
        """Ends of other rules: vehicles in grey under the stripes."""
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        a = Image.fromarray(self.end(0).rgba)
        d = ImageDraw.Draw(a)
        r = self.rng
        c = SIZE / 2
        for s in (-1, 1):
            g = r.randint(60, 170)
            x, y, w, h = c + s * r.uniform(38, 50), c + r.uniform(-6, 6), r.uniform(26, 36), r.uniform(14, 34)
            d.rounded_rectangle([x - w, y - h, x + w, y + h], radius=9, fill=(g, g, g, 255))
        p.paste(a, (0, 0))
        return Art(np.array(p), ignore=True, name='slashed')

    # -- plates --------------------------------------------------------------------------
    def plate(self, kind):
        r = self.rng
        h = round(SIZE * r.uniform(0.4, 0.8))
        p = Image.new('RGBA', (SIZE, h), (255, 255, 255, 255))
        d = ImageDraw.Draw(p)
        ink = (12, 12, 12, 255)
        if r.random() < 0.9:
            d.rounded_rectangle([5, 5, SIZE - 6, h - 6], radius=r.randint(6, 18), outline=ink, width=r.randint(4, 8))
        m = 24
        box = (m, m, SIZE - m, h - m)
        half = (m, m, SIZE - m, h / 2 - 3), (m, h / 2 + 3, SIZE - m, h - m)
        font = self.pick_font(0.8)
        if kind == 'wet':
            t = r.choice(['bei Nässe'] * 6 + ['bei nasser Fahrbahn', 'BEI NÄSSE', 'bei Regen'])
            if h > 0.55 * SIZE and r.random() < 0.6:
                a, b = t.split(' ', 1)
                self.text(p, a, half[0], ink, font)
                self.text(p, b, half[1], ink, font)
            else:
                self.text(p, t, box, ink, font)
        elif kind == 'time':
            a, b = r.choice([(22, 6), (22, 6), (22, 5), (20, 6), (6, 18), (7, 17), (7, 18), (8, 16), (6, 22), (16, 18), (r.randint(0, 23), r.randint(0, 24))])
            t = f"{a}{r.choice([' - ', '-', '–', ' – '])}{b} h"
            if h > 0.6 * SIZE and r.random() < 0.3:
                third = (h - 2 * m) / 3
                for i, line in enumerate((r.choice(['Mo-Fr', 'Mo - Fr', 'werktags']), t, r.choice(['Schulweg', 'Schule', 'Kita']))):
                    self.text(p, line, (m, m + i * third + 3, SIZE - m, m + (i + 1) * third - 3), ink, font)
            elif r.random() < 0.35:
                self.text(p, r.choice(['Mo - Fr', 'Mo-Fr', 'Mo - Sa', 'werktags', 'Schultage', 'Mo, Di, Do']), half[0], ink, font)
                self.text(p, t, half[1], ink, font)
            elif h > 0.55 * SIZE and r.random() < 0.3:
                self.text(p, r.choice(['Lärmschutz', 'Schule']), half[0], ink, font)
                self.text(p, t, half[1], ink, font)
            else:
                self.text(p, t, box, ink, font)
        elif kind == 'info':
            k = r.random()
            if k < 0.35:
                n = r.choice([f'{r.randint(1, 20) * 100} m', f'{r.randint(1, 9)} km', f'{r.uniform(1, 9):.1f} km'.replace('.', ',')])
                if r.random() < 0.55:
                    for s in (0, 1):                           # length of the stretch: arrows left and right
                        x = m + 12 if s == 0 else SIZE - m - 12
                        d.line([x, h - m, x, m + 6], fill=ink, width=6)
                        d.polygon([(x - 10, m + 18), (x + 10, m + 18), (x, m)], fill=ink)
                    box = (m + 30, m, SIZE - m - 30, h - m)
                self.text(p, n, box, ink, font)
            else:
                t = r.choice(['Lärm-|schutz'] * 2 + ['Lärmschutz'] * 4 + ['Luftreinhaltung', 'Unfallgefahr', 'Schule', 'Kindergarten', 'Straßen-|schäden', 'Kein|Winterdienst', 'Rollsplitt',
                              'Baustellen-|ausfahrt', 'Luftrein-|haltung', 'Spurrinnen', 'Nebel', 'Altenheim', 'Brücken-|schäden', 'Ende',
                              'Bankett|nicht befahrbar', 'Radfahrer|kreuzen', 'RAPPEL', 'Tunnel', 'Krankenhaus', 'Dorfgebiet', 'Testphase'])
                a = t.split('|')
                if len(a) == 2:
                    self.text(p, a[0], half[0], ink, font)
                    self.text(p, a[1], half[1], ink, font)
                else:
                    self.text(p, t, box, ink, font)
        elif r.random() < 0.25:                                # arrow: limit of a side road or exit
            self.arrow(d, SIZE / 2, h / 2, h * 0.27, ink)
        elif r.random() < 0.3:
            self.text(p, r.choice(['Ausfahrt'] * 3 + ['Abfahrt', 'auf der Ausfahrt', 'Parkplatz', 'Rastplatz']), box, ink, font)
        else:                                                  # weight limits and drawn trucks
            y = h / 2
            if r.random() < 0.35:
                t = f"{r.choice([2.8, 3.5, 7.5, 12, 5.5, 18]):g} t".replace('.', ',')
                self.text(p, r.choice(['', 'über ', '> ']) + t, half[0] if h > 0.6 * SIZE else box, ink, font)
                y = h * 0.72 if h > 0.6 * SIZE else None
            if y is not None:
                hh = min(h * 0.24, 40)
                x0 = r.uniform(30, 70)
                x1 = SIZE - r.uniform(30, 70)
                cab = x0 + (x1 - x0) * r.uniform(0.2, 0.34)
                d.rectangle([cab + 5, y - hh, x1, y + hh * 0.6], fill=ink)
                d.rectangle([x0, y - hh * r.uniform(0.3, 0.7), cab, y + hh * 0.6], fill=ink)
                for x in (x0 + 18, x1 - 18, x1 - 48):
                    d.ellipse([x - 11, y + hh * 0.35, x + 11, y + hh * 0.35 + 22], fill=ink)
        return Art(np.array(p), value=PLATES.index(kind), name='plate')

    def arrow(self, d, x, y, size, ink):
        turn = math.radians(self.rng.choice([0, 180, -45, -135, -90]) + self.rng.uniform(-5, 5))
        c, s = math.cos(turn), math.sin(turn)
        shape = [(-1.6, -0.22), (0.5, -0.22), (0.2, -0.95), (0.7, -0.95), (1.6, 0), (0.7, 0.95), (0.2, 0.95), (0.5, 0.22), (-1.6, 0.22)]
        k = min(size / max(0.6, abs(1.6 * s) + 0.5 * abs(c)), 0.25 * SIZE)
        d.polygon([(x + k * (a * c - b * s), y + k * (a * s + b * c)) for a, b in shape], fill=ink)

    def board(self):
        """Any other board near a sign: triangle, blue or yellow panel."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        if r.random() < 0.6:
            tip = [(SIZE / 2, 20), (4, SIZE - 20), (SIZE - 4, SIZE - 20)]
            if r.random() < 0.3:
                tip = [(x, SIZE - y) for x, y in tip]
            cx, cy = sum(x for x, _ in tip) / 3, sum(y for _, y in tip) / 3
            d.polygon(tip, fill=(200, 20, 35, 255))
            d.polygon([(cx + (x - cx) * 0.68, cy + (y - cy) * 0.68) for x, y in tip], fill=(255, 255, 255, 255))
            d.ellipse([cx - 20, cy - 24, cx + 20, cy + 26], fill=(10, 10, 10, 255))
        else:
            d.rectangle([0, 0, SIZE, SIZE], fill=r.choice([(0, 80, 170, 255), (250, 200, 0, 255), (255, 255, 255, 255), (30, 30, 30, 255)]))
            self.pictogram(d, SIZE * 0.4)
        return Art(np.array(p), name='board')


# -- official artwork ----------------------------------------------------------------------
PLATE_RULES = [('wet', r'_1053-35|_1052-36'),
               ('time', r'_104[0-2]-'),
               ('others', r'_1000-|_1010-5[1-7]|_1010-6[0-9]|_1048-|_1049-|_1053-37'),
               ('info', r'_100[1-8]-|_1012-|_1013-|_1053-3[0-4]')]


def official_pictures(folder, width):
    """The SVG files of a folder -> (file name, RGBA picture)."""
    import resvg_py
    for f in sorted(os.listdir(folder)):
        try:
            data = resvg_py.svg_to_bytes(svg_string=open(os.path.join(folder, f), encoding='utf-8').read(), width=width)
        except (ValueError, UnicodeDecodeError, OSError):
            continue
        m = cv2.imdecode(np.frombuffer(bytes(data), np.uint8), cv2.IMREAD_UNCHANGED)
        if m is not None and m.ndim == 3 and m.shape[2] == 4 and m.shape[0] > 0.1 * m.shape[1]:
            yield f, cv2.cvtColor(m, cv2.COLOR_BGRA2RGBA)


def load_official(folder):
    """-> list of Art; `plates` of them carry the index into PLATES as value."""
    signs, plates = [], []
    for f, m in official_pictures(folder, SIZE):
        if not 0.3 < m.shape[0] / m.shape[1] < 2.2:
            continue
        if f.startswith('Zusatz'):
            kind = next((k for k, rule in PLATE_RULES if re.search(rule, f)), None)
            if kind:
                plates.append(Art(m, value=PLATES.index(kind), name=f))
            continue
        number = re.match(r'Zeichen_(\d+)(\.\d)?(-(\d+))?', f)
        if not number or 'integriertem' in f:
            continue
        n, v = int(number[1]), int(number[4] or 0)
        older = re.search(r'\((\d+)_km', f)                    # "Zeichen 274 (40 km)" of 1970
        if older:
            v = int(older[1])
        art = Art(m, name=f)
        if n == 274 and not number[2] and v in VALUES:
            art.kind, art.value = LIMIT, v
        elif n == 278 and v in VALUES:
            art.kind, art.value = END_LIMIT, v
        elif n == 282:
            art.kind = END_ALL
        elif n == 274 or n == 310 or n == 311:
            continue                                           # zone signs are drawn: the ring must be located
        art.ignore = art.kind == OTHER and 250 <= n <= 281
        signs.append(art)
    return signs, plates


class Stock:
    """Drawing takes time, so every picture is used about ten times before a new one replaces it."""

    def __init__(self, make, size, rng):
        self.make, self.size, self.rng, self.items = make, size, rng, []

    def __call__(self):
        if len(self.items) < self.size:
            self.items.append(self.make().prepare())
            return self.items[-1]
        i = self.rng.randrange(self.size)
        if self.rng.random() < 0.1:
            self.items[i] = self.make().prepare()
        return self.items[i]


class Shop:
    """Hands out sign and plate pictures in useful proportions."""

    def __init__(self, svg_dir, font_dir, seed):
        self.rng = random.Random(seed)
        self.paint = Painter(font_dir, self.rng)
        signs, self.plates = load_official(svg_dir)
        self.limits = {a.value: a for a in signs if a.kind == LIMIT}
        self.ends = {a.value: a for a in signs if a.kind == END_LIMIT}
        self.end_all = [a for a in signs if a.kind == END_ALL]
        self.round = [a for a in signs if a.kind == OTHER and a.ignore]
        self.boards = [a for a in signs if a.kind == OTHER and not a.ignore]
        self.limit, self.end = Stock(self.new_limit, 500, self.rng), Stock(self.new_end, 250, self.rng)
        self.other, self.board = Stock(self.new_other, 600, self.rng), Stock(self.new_board, 150, self.rng)
        stocks = [Stock(lambda k=k: self.new_plate(k), 120, self.rng) for k in PLATES[1:]]
        self.plate = lambda kind: stocks[PLATES.index(kind) - 1]()

    def new_limit(self):
        r, v = self.rng, self.rng.choice(VALUES)
        k = r.random()
        if k < 0.15:
            return self.paint.led(str(v), LIMIT, v)
        if k < 0.23:
            return self.paint.zone(r.choice([v, 30, 30, 20]))
        if k < 0.60 and v in self.limits:
            return self.limits[v]
        return self.paint.limit(v)

    def new_end(self):
        r, v = self.rng, self.rng.choice(VALUES)
        k = r.random()
        if k < 0.35:
            return r.choice(self.end_all) if self.end_all and r.random() < 0.5 else self.paint.end()
        if k < 0.42:
            return self.paint.zone(r.choice([30, 30, 20, v]), end=True)
        if k < 0.70 and v in self.ends:
            return self.ends[v]
        return self.paint.end(v)

    def new_other(self):
        r = self.rng
        k = r.random()
        if k < 0.30 and self.round:
            return r.choice(self.round)
        if k < 0.58:
            return self.paint.other_ring()
        if k < 0.72:
            return self.paint.black_ring()
        if k < 0.82:
            return self.paint.slashed()
        if k < 0.90:
            return self.paint.coloured_disc()
        if k < 0.93:
            return self.paint.led(self.paint.odd_text(), OTHER, 0)
        return self.new_board()

    def new_board(self):
        return self.rng.choice(self.boards) if self.boards and self.rng.random() < 0.6 else self.paint.board()

    def new_plate(self, kind):
        fit = [a for a in self.plates if a.value == PLATES.index(kind)]
        return self.rng.choice(fit) if fit and self.rng.random() < 0.45 else self.paint.plate(kind)
