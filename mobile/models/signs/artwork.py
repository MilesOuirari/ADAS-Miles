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
        self.spots = []        # more places like `disc` that look like a sign and are none for us, and what is below them
        self.below = 0         # number of the plate that is part of the drawing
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

    # -- zones ---------------------------------------------------------------------------
    def zone(self, value, end=False):
        """White board "ZONE 30" with a round sign on it (274.1), or its end in grey under black lines (274.2). The round part is what
        counts. The lines cross the whole board: they leave the ring and still mean the end, unlike the line of a lane."""
        grey = self.zone_grey() if end else None
        if end:
            ring = self.grey_ring(str(value), grey)
        else:
            ring = self.limit(value).rgba
            if self.rng.random() < 0.4:                        # the sun takes the red first: without lines it is still no end
                rgb = ring[..., :3].astype(np.float32)
                red = np.clip((rgb[..., :1] - rgb[..., 1:].min(2, keepdims=True)) / 150, 0, 1)
                ring = np.dstack([rgb + (255 - rgb) * red * self.rng.uniform(0.3, 0.9), ring[..., 3]]).astype(np.uint8)
            ring = Image.fromarray(ring)
        art = self.zone_board(ring, grey)
        art.kind, art.value = END_LIMIT if end else LIMIT, value
        return art

    def other_zone(self):
        """Zones for something else (242, 244, 270, 290) and their ends. The ends look like the one of a 30 zone, but the limit stays."""
        r = self.rng
        grey = self.zone_grey() if r.random() < 0.75 else None
        c, kind = SIZE / 2, r.choice(['text', 'parking', 'figures'])
        if kind == 'text':
            words = r.choice([['Umwelt'], ['UMWELT', 'ZONE'], ['Umwelt', 'ZONE'], [r.choice(['LKW', 'BUS', 'P', 'TAXI', '3,5t', '7,5t', '12t'])]])
            p = self.grey_ring('', grey) if grey else self.ring()[0]
            for i, word in enumerate(words):
                y, h = c + (i - (len(words) - 1) / 2) * 0.24 * SIZE, 0.09 * SIZE
                self.text(p, word, (0.2 * SIZE, y - h, 0.8 * SIZE, y + h), grey or (12, 12, 12, 255))
        else:
            p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
            d = ImageDraw.Draw(p)
            blue = (r.randint(0, 40), r.randint(60, 105), r.randint(140, 200), 255)
            if kind == 'parking':                              # no stopping: one stroke or a cross over the disc
                pale, rim = r.randint(170, 240), grey or (195, 20, 35, 255)
                disc(d, c - 1, rim)
                disc(d, 0.8 * c, (pale, pale, pale, 255) if grey else blue)
                for s in (1, -1)[:r.choice([1, 1, 2])]:
                    d.line([0.44 * c, c - 0.56 * s * c, 1.56 * c, c + 0.56 * s * c], fill=rim, width=round(0.17 * c))
            else:                                              # white people and bicycles on a disc
                disc(d, c - 1, grey or blue)
                for _ in range(r.randint(2, 4)):
                    x, y, w, h = c + r.uniform(-0.4, 0.4) * c, c + r.uniform(-0.2, 0.2) * c, r.uniform(0.05, 0.22) * c, r.uniform(0.12, 0.4) * c
                    d.rounded_rectangle([x - w, y - h, x + w, y + h], radius=0.6 * min(w, h), fill=(255, 255, 255, 255))
                    d.ellipse([x - 0.1 * c, y - h - 0.2 * c, x + 0.1 * c, y - h], fill=(255, 255, 255, 255))
        art = self.zone_board(p, grey)
        art.ignore = True
        return art

    def zone_grey(self):
        g = self.rng.randint(85, 175) if self.rng.random() < 0.8 else self.rng.randint(30, 85)
        return g, g, g + self.rng.randint(-4, 6), 255

    def grey_ring(self, number, grey):
        """Round part of the end of a zone: ring and number in one grey, in France also a darker number."""
        p, inner = self.ring((255, 255, 255, 255), grey)
        if number:
            k = self.rng.randint(20, 110)
            self.number(p, inner, number, grey if self.rng.random() < 0.8 else (k, k, k, 255))
        return p

    def zone_board(self, ring, grey):
        """Board with this round part. `grey`: colour of its text if it is an end, which has lines across, or None."""
        r = self.rng
        tall = 1.0 if r.random() < 0.7 else r.uniform(1.0, 1.45)
        w, h = 2 * SIZE, round(2 * SIZE * tall)
        g = r.randint(238, 255)
        p = Image.new('RGBA', (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        d.rounded_rectangle([0, 0, w - 1, h - 1], radius=r.uniform(0.02, 0.07) * w, fill=(g, g, g, 255))
        inset, edge = r.uniform(0.0, 0.025) * w, r.uniform(0.008, 0.022) * w
        s, high = round(w * r.uniform(0.58, 0.76)), r.uniform(0.09, 0.15) * w
        above = tall > 1.15 and r.random() < 0.6               # France: the word stands above the ring
        gap = r.uniform(0.2, 0.45) * max(4, h - s - high)      # from the ring to the edge that is next to it
        x, y = (w - s) // 2 + r.randint(-6, 6), round(h - s - gap if above else gap)
        ring = ring.resize((s, s), Image.LANCZOS)
        band = r.random() < 0.25                               # old signs and France have one wide line instead of three to five
        lines = self.zone_lines(w, h, inset + edge, band) if grey else None
        under = r.random() < (0.6 if band else 0.1)            # the lines stop at the ring
        if grey and under:
            p.paste(*lines)
        p.paste(ring, (x, y), ring)
        half, mid = r.uniform(0.2, 0.34) * w, y / 2 if above else (y + s + h) / 2
        ink = grey if grey and r.random() < 0.8 else (15, 15, 15, 255)
        self.text(p, 'FIN DE ZONE' if above and grey else 'ZONE', (w / 2 - half, mid - high / 2, w / 2 + half, mid + high / 2), ink)
        if grey and not under:
            p.paste(*lines)
        if r.random() < 0.85:
            ink = (15, 15, 15, 255) if r.random() < 0.85 else (150, 150, 150, 255)
            d.rounded_rectangle([inset, inset, w - 1 - inset, h - 1 - inset], radius=0.045 * w, outline=ink, width=round(edge))
        art = Art(np.array(p.resize((SIZE, h // 2), Image.LANCZOS)), name='zone')
        art.disc = ((x + s / 2) / w, (y + s / 2) / w, s / w)
        art.below = 0 if above else PLATES.index('info')       # the word below the ring says nothing about who is meant
        return art

    def zone_lines(self, w, h, inset, band):
        """Lines from the lower left to the upper right corner of a board: three to five thin ones, or one wide `band`.
        -> what `paste` needs: colour, place and mask."""
        r = self.rng
        bar = Image.new('L', (3 * w, 3 * w), 0)                # larger than the board, to be turned
        d, c, dark = ImageDraw.Draw(bar), 1.5 * w, r.randint(5, 50)
        if not band:
            n, step = r.choice([3, 4, 5, 5, 5]), r.uniform(0.03, 0.05) * w
            wide = r.uniform(0.35, 0.55) * step
        else:
            n, step, wide = 1, 0, r.uniform(0.05, 0.15) * w
            dark = dark if r.random() < 0.5 else r.randint(60, 150)
        for i in range(n):
            y = c + (i - (n - 1) / 2) * step
            d.rectangle([0, y - wide / 2, 3 * w, y + wide / 2], fill=255)
        bar = bar.rotate(math.degrees(math.atan2(h, w)) + r.gauss(0, 2.5), Image.BICUBIC)
        x, y, m = round(w + r.gauss(0, 0.015) * w), round(c - h / 2 + r.gauss(0, 0.025) * w), max(1, round(inset))
        inside = np.zeros((h, w), np.uint8)
        inside[m:-m, m:-m] = np.array(bar.crop((x, y, x + w, y + h)))[m:-m, m:-m]
        return Image.new('RGBA', (w, h), (dark, dark, dark, 255)), (0, 0), Image.fromarray(inside)

    # -- look-alikes ---------------------------------------------------------------------
    def odd_text(self):
        r = self.rng
        kind = r.randrange(7)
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
        if kind == 5:                                          # nearly the number of a limit
            return r.choice(['S', 'S', 'S', 'B', 'G', 'Z', 'O', '6', '8', '3', '9', 'SO', '3O', 'BO', '5,5', '15', '55', '150', '0'])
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

    # -- numbers that are no speed -------------------------------------------------------
    def quantity(self, p, number, unit, x, y, h, room):
        """Number and unit on one line, at most `room` wide. The unit is mostly smaller and stands on the same base line."""
        r = self.rng
        name = self.pick_font()
        font, bold = self.font(name, 160), r.randint(0, 2 if 'Bold' in name else 6)
        whole, _, part = number.partition(',')
        small = r.uniform(0.35, 0.8) if r.random() < (0.5 if len(number) == 1 else 0.8) else 1.0
        pieces = [(whole, 1.0, 0.0)]
        if part:                                               # "5,5": the digit behind the comma is often smaller
            pieces.append((',' + part, r.choice([1.0, r.uniform(0.6, 0.85)]), 0.02))
        pieces.append((unit, small, r.choice([0.0, 0.03, 0.08, 0.15, 0.25, 0.35])))
        digit = font.getbbox('0')
        k = h / (digit[3] - digit[1])
        spans = [(font.getlength(text) * k * size, gap * h) for text, size, gap in pieces]
        total = sum(w + gap for w, gap in spans)
        narrow = max(0.6, min(1.0, room / total)) * (r.uniform(0.85, 1.0) if r.random() < 0.5 else 1.0)
        k *= min(1.0, room / (total * narrow))
        left, foot = x - total * narrow * min(1.0, room / (total * narrow)) / 2, y + digit[3] * k - (digit[3] + digit[1]) * k / 2
        for (text, size, _), (w, gap) in zip(pieces, spans):
            q = k * size
            left += gap * narrow
            box = font.getbbox(text)
            glyph = Image.new('L', (box[2] - box[0] + 8, box[3] - box[1] + 8), 0)
            ImageDraw.Draw(glyph).text((4 - box[0], 4 - box[1]), text, font=font, fill=255, stroke_width=bold)
            glyph = glyph.resize((max(1, round(glyph.width * q * narrow)), max(1, round(glyph.height * q))), Image.LANCZOS)
            at = round(left + (box[0] - 4) * q * narrow), round(foot + (box[1] - 4 - digit[3]) * q)
            p.paste(Image.new('RGBA', glyph.size, (10, 10, 12, 255)), at, glyph)
            left += font.getlength(text) * q * narrow

    def lorry(self, d, x, y, w, h):
        """Side view of a lorry around x, y that drives to the left or to the right."""
        r = self.rng
        s, ink, cab = r.choice([-1, 1]), (10, 10, 12, 255), r.uniform(0.2, 0.32)
        across = lambda a, b: sorted((x + s * a * w, x + s * b * w))
        for a, b, top in ((-0.5, 0.45 - cab, -0.5), (0.5 - cab, 0.5, r.uniform(-0.3, 0.0))):
            x0, x1 = across(a, b)
            d.rectangle([x0, y + top * h, x1, y + 0.25 * h], fill=ink)
        for a in (-0.38, r.uniform(-0.25, -0.05), 0.36):
            d.ellipse([x + s * a * w - 0.22 * h, y + 0.08 * h, x + s * a * w + 0.22 * h, y + 0.5 * h], fill=ink)

    def measure(self):
        """Red ring with a weight, an axle load, a width, a height, a length or a distance: German signs 262 to 266 and 273,
        French and Austrian ones. The number is often one that is also a limit, and then only the unit tells the difference."""
        r = self.rng
        p, inner = self.ring()
        d = ImageDraw.Draw(p)
        c, ink = SIZE / 2, (10, 10, 12, 255)
        kind = r.choices(['weight', 'below', 'lorry', 'axle', 'width', 'height', 'length', 'gap'], [42, 17, 8, 8, 7, 8, 5, 5])[0]
        unit = 'm' if kind in ('width', 'height', 'length', 'gap') else 't'
        k = r.random()
        if k < 0.25:                                           # "9t" looks like 90
            number = str(r.randint(2, 9))
        elif k < 0.75:
            number = str(r.choice([*VALUES, 7, 30, 30, 40, 60, 80, 90, 100, 110, 120, 130] if unit == 't' else [*VALUES, 7]))
        else:
            number = r.choice([2.8, 3.5, 3.5, 5.5, 7.5, 9, 12, 15, 16, 18, 24, 25, 26, 38, 44]) if unit == 't' else r.randint(18, 48) / 10
            number = f'{number:g}'.replace('.', ',')
        line = lambda y, low, high, room: self.quantity(p, number, unit, c, c + y * inner, r.uniform(low, high) * inner, room * inner)
        if kind == 'weight':
            line(r.uniform(-0.04, 0.04), 0.62 if len(number) > 2 else 0.68, 0.85 if len(number) > 2 else 1.12, r.uniform(1.45, 1.85))
        elif kind == 'below':
            h, y = r.uniform(0.7, 1.0) * inner, c - r.uniform(0.15, 0.25) * inner
            font = self.pick_font()
            self.text(p, number, (c - 0.72 * inner, y - h / 2, c + 0.72 * inner, y + h / 2), ink, font, r.randint(0, 4))
            x, y, h = c + r.choice([0, 0, r.uniform(-0.35, 0.35)]) * inner, y + h / 2 + r.uniform(0.04, 0.1) * inner, r.uniform(0.25, 0.42) * inner
            self.text(p, unit, (x - h, y, x + h, y + h), ink, font, r.randint(0, 3))
        elif kind == 'lorry':
            s = r.choice([-1, 1])                              # above the number or below it
            self.lorry(d, c, c + 0.38 * s * inner, r.uniform(0.8, 1.15) * inner, r.uniform(0.35, 0.5) * inner)
            line(-0.3 * s, 0.4, 0.6, 1.4)
        elif kind == 'axle':
            line(r.uniform(-0.45, -0.35), 0.38, 0.6, 1.25)
            y, a, w = c + r.uniform(0.38, 0.5) * inner, r.uniform(0.4, 0.6) * inner, r.uniform(0.05, 0.16) * inner
            d.line([c - a, y, c + a, y], fill=ink, width=round(0.06 * inner))
            for x in (c - a, c + a):
                d.rectangle([x - w, y - 0.22 * inner, x + w, y + 0.22 * inner], fill=ink)
            d.ellipse([c - 0.1 * inner, y - 0.1 * inner, c + 0.1 * inner, y + 0.1 * inner], fill=ink)
            if r.random() < 0.6:
                d.line([c, y - 0.42 * inner, c, y - 0.2 * inner], fill=ink, width=round(0.06 * inner))
        elif kind in ('width', 'height'):
            line(0, 0.5, 0.8, 1.15 if kind == 'width' else 1.5)
            for s in (-1, 1):
                a, b = s * r.uniform(0.95, 1.0) * inner, r.uniform(0.18, 0.3) * inner
                tip = [(a, -b), (a, b), (0.72 * a, 0)]
                d.polygon([(c + x, c + y) if kind == 'width' else (c + y, c + x) for x, y in tip], fill=ink)
        elif kind == 'length':
            self.lorry(d, c, c - 0.25 * inner, r.uniform(0.9, 1.2) * inner, r.uniform(0.4, 0.55) * inner)
            y = c + 0.42 * inner
            line(0.42, 0.22, 0.38, 0.75)
            for s in (-1, 1):
                d.polygon([(c + s * 0.5 * inner, y - 0.14 * inner), (c + s * 0.5 * inner, y + 0.14 * inner), (c + s * 0.78 * inner, y)], fill=ink)
        else:                                                  # between two vehicles
            line(r.uniform(-0.5, -0.38), 0.32, 0.5, 1.2)
            for s in (-1, 1):
                x0, x1 = sorted((c + s * r.uniform(0.2, 0.35) * inner, c + s * r.uniform(0.7, 0.88) * inner))
                d.rectangle([x0, c, x1, c + 0.4 * inner], fill=ink)
                d.ellipse([(x0 + x1) / 2 - 0.1 * inner, c + 0.3 * inner, (x0 + x1) / 2 + 0.1 * inner, c + 0.5 * inner], fill=ink)
        return Art(np.array(p), ignore=True, name='measure')

    def bridge(self):
        """Yellow disc with a black edge at old bridges: weight class of military vehicles, mostly with arrows for one or two of them."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c, ink = SIZE / 2, (12, 12, 12, 255)
        yellow = (r.randint(235, 255), r.randint(175, 225), r.randint(0, 60), 255)
        disc(d, c - 1, yellow if r.random() < 0.5 else (255, 255, 255, 255))
        disc(d, c - r.uniform(1, 6), ink)
        inner = r.uniform(0.8, 0.92) * c
        disc(d, inner, yellow)
        number, kind = str(r.choice([*VALUES[2:], *VALUES[2:], 16, 24, 35, 45, 65, 85, 150])), r.random()
        y = c + (0 if kind < 0.2 else -0.25 if kind < 0.8 else 0.25) * inner
        h, w = r.uniform(0.6, 0.8) * inner, r.uniform(0.6, 0.75) * inner
        self.text(p, number, (c - w, y - h / 2, c + w, y + h / 2), ink, None, r.randint(0, 5))
        if kind >= 0.8:
            self.lorry(d, c, c - 0.45 * inner, 0.9 * inner, 0.4 * inner)
        elif kind >= 0.2:
            for x, s in [(0, -1)] if r.random() < 0.4 else [(-0.3, 1), (0.3, -1)]:
                x, y, a = c + x * inner, c + 0.48 * inner, r.uniform(0.2, 0.28) * inner
                d.line([x, y - s * a, x, y + 0.2 * s * a], fill=ink, width=round(0.12 * inner))
                d.polygon([(x - 0.7 * a, y + 0.1 * s * a), (x + 0.7 * a, y + 0.1 * s * a), (x, y + s * a)], fill=ink)
        return Art(np.array(p), ignore=True, name='bridge')

    def clock(self):
        """Round clock. Its hands look like the stripes of an end sign."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c, dark = SIZE / 2, r.random() < 0.12
        g = r.randint(10, 90)
        rim = r.choice([(g, g, g + 5, 255), (g, g, g + 5, 255), (190, 190, 190, 255), tuple(r.randint(0, 200) for _ in range(3)) + (255,)])
        face, ink = ((20, 20, 24, 255), (240, 240, 235, 255)) if dark else ((r.randint(235, 255),) * 2 + (r.randint(215, 255), 255), (15, 15, 18, 255))
        disc(d, c - 1, rim)
        inner = c * r.uniform(0.84, 0.97)
        disc(d, inner, face)
        at = lambda turn, q: (c + q * inner * math.sin(turn), c - q * inner * math.cos(turn))
        numbers, font = r.random() < 0.3, self.pick_font(0.3)
        for i in range(12):
            turn = i * math.pi / 6
            if numbers:
                x, y = at(turn, 0.8)
                self.text(p, str(i or 12), (x - 0.12 * inner, y - 0.1 * inner, x + 0.12 * inner, y + 0.1 * inner), ink, font)
            elif r.random() < 0.98:
                d.line([at(turn, r.uniform(0.7, 0.82)), at(turn, 0.95)], fill=ink, width=round((0.1 if i % 3 == 0 else 0.06) * inner))
        minute = r.uniform(0, 2 * math.pi) if r.random() < 0.65 else math.pi / 4 + r.choice([0, math.pi]) + r.gauss(0, 0.2)
        hour = r.uniform(0, 2 * math.pi) if r.random() < 0.6 else minute + math.pi + r.gauss(0, 0.2)
        wide = r.uniform(0.05, 0.1) * inner
        for turn, long, w in ((hour, r.uniform(0.45, 0.62), 1.3 * wide), (minute, r.uniform(0.72, 0.9), wide)):
            d.line([at(turn, -r.uniform(0.0, 0.25)), at(turn, long)], fill=ink, width=round(w))
        if r.random() < 0.3:
            d.line([at(minute + 2, -0.2), at(minute + 2, 0.85)], fill=(200, 20, 30, 255), width=round(0.03 * inner))
        return Art(np.array(p), ignore=True, name='clock')

    def logo(self):
        """Round company sign with coloured slashes or a few letters."""
        r = self.rng
        p = Image.new('RGBA', (SIZE, SIZE), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c, colour = SIZE / 2, lambda: tuple(r.choice([(180, 20, 30), (10, 70, 150), (20, 120, 60), (235, 150, 10), (95, 95, 100), (20, 20, 22)])) + (255,)
        disc(d, c - 1, colour())
        inner = c * r.uniform(0.6, 0.96)
        disc(d, inner, (255, 255, 255, 255) if r.random() < 0.8 else colour())
        if r.random() < 0.7:
            n, wide = r.randint(1, 4), r.uniform(0.07, 0.25) * inner
            ink = r.choice([(180, 20, 30, 255), (10, 70, 150, 255), (20, 120, 60, 255), (235, 150, 10, 255)])      # black: an end sign
            a = r.choice([-1, 1]) * r.uniform(0.6, 0.95)
            for i in range(n):
                q = (i - (n - 1) / 2) * r.uniform(1.6, 2.2) * wide
                x, y = q * math.cos(a), q * math.sin(a)
                k = r.uniform(0.5, 0.8) * inner
                d.line([c + x - k * math.sin(a), c + y + k * math.cos(a), c + x + k * math.sin(a), c + y - k * math.cos(a)], fill=ink, width=round(wide))
        if r.random() < 0.5:
            name = ''.join(r.choice('ABCDEFGHKLMNOPRSTUVWZ&+') for _ in range(r.randint(1, 3)))
            self.text(p, name, (c - 0.6 * inner, c - 0.35 * inner, c + 0.6 * inner, c + 0.35 * inner), colour())
        return Art(np.array(p), ignore=True, name='logo')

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

    def diamond(self, end=False):
        """Priority road (306) and its end (307): white edge, yellow centre, from fresh to nearly white."""
        r = self.rng
        big = 2 * SIZE
        p = Image.new('RGBA', (big, big), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        c, pale = big / 2, r.random() ** 2
        square = lambda q, fill: d.polygon([(c, c - q), (c + q, c), (c, c + q), (c - q, c)], fill=fill)
        g = r.randint(10, 90)
        square(c - 1, (g, g, g, 255) if r.random() < 0.6 else (255, 255, 255, 255))
        square(0.96 * c, (255, 255, 255, 255))
        square(r.uniform(0.55, 0.68) * c, tuple(round(a + (b - a) * pale) for a, b in zip((250, r.randint(180, 215), 10), (250, 240, 215))) + (255,))
        if end:
            for i in range(-2, 3):
                q = i * 0.075 * c
                d.line([0.52 * c + q, 1.48 * c + q, 1.48 * c + q, 0.52 * c + q], fill=(20, 20, 20, 255), width=round(0.035 * c))
        return Art(np.array(p.resize((SIZE, SIZE), Image.LANCZOS)), name='diamond')

    def carrier(self, sign):
        """A round sign on a plain panel, as on trailers of road works and gantries. It counts like one on a pole."""
        r = self.rng
        h = round(SIZE * r.uniform(1.0, 1.9))
        ground = r.choice([(255, 255, 255, 255), (255, 255, 255, 255), (250, 200, 0, 255), (225, 245, 40, 255), (150, 152, 155, 255), (20, 20, 22, 255)])
        p = Image.new('RGBA', (SIZE, h), ground)
        d = ImageDraw.Draw(p)
        ink = (12, 12, 12, 255) if sum(ground[:3]) > 200 else (240, 240, 240, 255)
        if r.random() < 0.5:
            d.rectangle([4, 4, SIZE - 5, h - 5], outline=ink, width=r.randint(3, 7))
        s = round(SIZE * r.uniform(0.6, 0.85))
        x, y = (SIZE - s) // 2, r.randint(12, max(13, min(h - s - 8, 60)))
        ring = Image.fromarray(sign.rgba).resize((s, s), Image.LANCZOS)
        p.paste(ring, (x, y), ring)
        rest, text = h - y - s, 0
        if rest > 60 and r.random() < 0.6:
            self.text(p, r.choice(['Baustelle', 'STAU', 'Achtung', f'{r.randint(2, 20) * 100} m', f'{r.randint(1, 9)} km']), (24, y + s + 14, SIZE - 24, min(h - 12, y + s + 74)), ink)
            text = PLATES.index('info')
        art = Art(np.array(p), sign.kind, sign.value, name='carrier')
        art.disc, art.below = (0.5, (y + s / 2) / SIZE, s / SIZE), text
        return art

    # -- boards for lanes ----------------------------------------------------------------
    def lanes(self, sign=None):
        """Board that shows which way the lanes go: moved, joined, more or fewer of them (German signs 500 to 551, also in
        the colours of other countries). `sign`: gives round signs that are printed on some of the lanes. The line of the lane
        goes on below them, which means the same as a plate with an arrow: not for everybody."""
        r = self.rng
        big = 2 * SIZE
        tall = r.choice([1.28, 1.28, 1.28, r.uniform(0.75, 1.5)])
        strip = r.uniform(0.18, 0.28) if r.random() < 0.15 else 0.0          # distance below the lanes
        p = Image.new('RGBA', (big, round(big * (tall + strip))), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        white, black = (255, 255, 255, 255), (12, 12, 12, 255)
        ground, ink = r.choices([(white, black), ((250, r.randint(175, 210), 0, 255), black), ((0, 75, 165, 255), white), (black, white)], [78, 9, 9, 4])[0]
        d.rounded_rectangle([0, 0, big - 1, p.height - 1], radius=0.05 * big, fill=ground)
        if r.random() < 0.9:
            inset = r.uniform(0.008, 0.02) * big
            d.rounded_rectangle([inset, inset, big - inset, p.height - inset], radius=0.045 * big, outline=ink, width=round(r.uniform(0.01, 0.022) * big))
        wide, side = r.uniform(0.045, 0.075), r.choice([-1, 1])
        head = r.uniform(1.05, 1.3) * wide
        ways, thin = self.lane_ways(tall, side, wide, bool(sign))

        def line(points, w):
            d.line([(x * big, y * big) for x, y in points], fill=ink, width=round(w * big), joint='curve')
        for points in thin:
            line(points, 0.3 * wide)
        for points in ways:
            (x0, y0), (x1, y1) = points[-2:]
            n = math.hypot(x1 - x0, y1 - y0)
            u, v = (x1 - x0) / n, (y1 - y0) / n
            tip, foot = (x1 + 1.8 * head * u, y1 + 1.8 * head * v), (x1 - 0.1 * head * u, y1 - 0.1 * head * v)
            line(points, wide)
            d.polygon([(a * big, b * big) for a, b in (tip, (foot[0] - head * v, foot[1] + head * u), (foot[0] + head * v, foot[1] - head * u))], fill=ink)
        spots = []
        if sign:
            for points in r.sample(ways, min(len(ways), r.choice([1, 1, 2, 3]))):
                q = r.uniform(0.3, 0.45) if r.random() < 0.8 else r.uniform(0.45, 0.6)
                x, y = r.choice(points[len(points) // 3:max(len(points) // 3 + 1, 2 * len(points) // 3)])
                x, y = min(max(x, 0.6 * q), 1 - 0.6 * q), min(max(y, 0.6 * q), tall - 0.6 * q)
                if any(math.hypot(x - a, y - b) < 0.5 * (q + c) for a, b, c, _ in spots):
                    continue
                art, gap_round = sign(), 0.5 * q * r.uniform(1.0, 1.12)
                d.ellipse([(x - gap_round) * big, (y - gap_round) * big, (x + gap_round) * big, (y + gap_round) * big], fill=ground)
                ring = Image.fromarray(art.rgba).resize((round(q * big),) * 2, Image.LANCZOS)
                p.paste(ring, (round((x - q / 2) * big), round((y - q / 2) * big)), ring)
                spots.append((x, y, q, PLATES.index('others')))
        if strip:
            line([(0.02, tall), (0.98, tall)], 0.015)
            self.text(p, f'{r.randint(1, 20) * 100} m', (0.15 * big, (tall + 0.15 * strip) * big, 0.85 * big, (tall + 0.85 * strip) * big), ink)
        art = Art(np.array(p.resize((SIZE, round(p.height / 2)), Image.LANCZOS)), name='lanes')
        art.spots = spots + [(r.uniform(0.2, 0.8), r.uniform(0.2, 0.8) * tall, r.uniform(0.3, 0.8), None) for _ in range(2)]
        return art

    def lane_ways(self, tall, side, wide, printed):
        """Lines of the lanes from the bottom to the arrow and thin lines between them, in widths of the board."""
        r = self.rng
        low, high = 0.9 * tall, 0.2 * tall
        turned = lambda points: [(x, tall - y) for x, y in points]           # for the traffic that comes towards us
        bend = lambda x0, x1, a, b: [(x0 + (x1 - x0) * (3 - 2 * q) * q * q, a + (b - a) * q) for q in (i / 14 for i in range(15))]
        n = r.choice([1, 2, 2, 3, 3, 4, 5])
        gap = min(r.uniform(0.15, 0.3), 0.8 / n)
        kind = r.choices(['moved', 'short', 'straight', 'fewer', 'more', 'joined'], [90, 8, 40, 13, 12, 8] if printed else [45, 8, 14, 13, 12, 8])[0]
        ways, thin = [], []
        if kind == 'moved':
            n = min(n, 3)
            gap = r.uniform(0.14, 0.24)
            stay = r.choice([0, 0, 0, 1, 1, 2])
            shift = r.uniform(0.35, 0.65) if printed else r.uniform(0.25, 0.55)
            first = 0.5 - side * (shift + gap * (n - 1)) / 2 - side * 0.5 * gap * stay
            stretch = r.uniform(0.0, 0.4 if printed else 0.25) * tall
            for i in range(n):
                x = first + side * gap * i
                own = shift * (r.uniform(0.4, 0.8) if stay and i == 0 and r.random() < 0.4 else 1)
                ways.append([(x, low)] + bend(x, x + side * own, low - 0.4 * stretch, high + 0.6 * stretch) + [(x + side * own, high)])
            last = ways[-1][-1][0]
            ways += [[(last + side * gap * (i + 1), low), (last + side * gap * (i + 1), 0.5 * tall), (last + side * gap * (i + 1), high)] for i in range(stay)]
            x = r.uniform(0.35, 0.65)
            if r.random() < 0.6:                                             # the barrier with a hole in it
                a, b = r.uniform(0.02, 0.05), 0.14 * tall
                thin.append([(x - a, 0.03), (x - 0.4 * a, b), (x + 0.4 * a, b), (x + a, 0.03)])
                if r.random() < 0.6:
                    thin.append(turned(thin[0]))
            elif r.random() < 0.4:
                thin.append([(x, 0.07 * tall), (x, 0.93 * tall)])
        elif kind == 'short':
            n = min(n, 3)
            first, amount = 0.5 - gap * (n - 1) / 2, side * r.uniform(0.05, 0.14)
            for i in range(n):
                x = first + gap * i
                a, b = 0.62 * tall, 0.38 * tall
                there = [(x, low), *bend(x, x + amount, low - 0.1, a), *bend(x + amount, x, b, high + 0.05), (x, high)]
                ways.append(turned(there) if i == 0 and n > 1 and r.random() < 0.4 else there)
        elif kind == 'joined':
            x0, y0 = r.uniform(0.12, 0.25), r.uniform(0.3, 0.45) * tall
            for i in range(max(2, n)):
                x, y = x0 + 0.15 * i, y0 + 0.13 * i
                straight = i < max(2, n) / 2
                ways.append([(x, y), (x + 0.25, y - 0.25)] if straight else [(x + 0.05, 0.95 * tall), (x + 0.05, y), (x + 0.25, y - 0.2)])
            if side < 0:
                ways = [[(1 - x, y) for x, y in w] for w in ways]
        else:
            first = 0.5 - gap * (n - 1) / 2
            ways = [[(first + gap * i, low), (first + gap * i, 0.5 * tall), (first + gap * i, high)] for i in range(n)]
            if n > 1 and r.random() < 0.35:
                for i in range(r.randint(1, n - 1)):
                    ways[i] = turned(ways[i])
            x, y = ways[-1 if side > 0 else 0][0][0] + side * gap, r.uniform(0.45, 0.6) * tall
            q = r.uniform(0.5, 0.8) * gap
            if kind == 'fewer':
                ways.append([(x, low), (x, y), (x - side * q, y - q)])
            elif kind == 'more':
                ways.append([(x + side * 0.0, y + q), (x - side * q, y), (x - side * q, high)] if r.random() < 0.5 else [(x + side * q, y + q), (x, y), (x, high)])
        most = max(abs(x - 0.5) for w in ways for x, _ in w)
        if most > 0.46 - wide:                                               # keep them on the board
            k = (0.46 - wide) / most
            ways = [[(0.5 + (x - 0.5) * k, y) for x, y in w] for w in ways]
        return ways, thin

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
        if re.search(r'\(\d+_km', f):                          # of 1970, "40 km": looks like "40 t"
            continue
        n, v = int(number[1]), int(number[4] or 0)
        art = Art(m, name=f)
        if n == 274 and not number[2] and v in VALUES:
            art.kind, art.value = LIMIT, v
        elif n == 278 and v in VALUES:
            art.kind, art.value = END_LIMIT, v
        elif n == 282:
            art.kind = END_ALL
        elif n == 274 or n == 310 or n == 311 or 500 <= n <= 551:
            continue                                           # zone signs are drawn: the ring must be located; lane boards, too: the official ones are for the test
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

    def __init__(self, svg_dir, font_dir, seed, lanes=0.2, measures=0.2, zones=0.08):
        self.rng = random.Random(seed)
        self.lanes, self.measures = lanes, measures            # shares of the boards for lanes and of the weights and sizes among the look-alikes
        self.zones = zones                                     # share of zone signs among the limits, the ends and the look-alikes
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
        if r.random() < self.zones:
            return self.paint.zone(r.choice([v, 30, 30, 20]))
        sign = self.limits[v] if k < 0.57 and v in self.limits else self.paint.limit(v)
        return self.paint.carrier(sign) if r.random() < 0.12 else sign

    def new_end(self):
        r, v = self.rng, self.rng.choice(VALUES)
        if r.random() < self.zones:
            return self.paint.zone(r.choice([30, 30, 30, 20, 20, v]), end=True)
        k = r.random()
        if k < 0.38:
            return r.choice(self.end_all) if self.end_all and r.random() < 0.5 else self.paint.end()
        sign = self.ends[v] if k < 0.68 and v in self.ends else self.paint.end(v)
        return self.paint.carrier(sign) if r.random() < 0.12 else sign

    def new_other(self):
        r = self.rng
        if r.random() < self.lanes:
            return self.paint.lanes(self.printed if r.random() < 0.6 else None)
        if r.random() < self.measures:
            return self.paint.measure()
        if r.random() < self.zones:
            return self.paint.other_zone()
        if r.random() < 0.2:
            return r.choice([self.paint.bridge, self.paint.bridge, self.paint.clock, self.paint.clock, self.paint.logo])()
        if r.random() < 0.06:
            return self.paint.diamond(r.random() < 0.4)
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

    def printed(self):
        """Round sign on a board for lanes."""
        r, v = self.rng, self.rng.choice(VALUES)
        k = r.random()
        if k < 0.45:
            return self.limits[v] if v in self.limits and r.random() < 0.4 else self.paint.limit(v)
        if k < 0.6:
            return self.ends[v] if v in self.ends and r.random() < 0.4 else self.paint.end(v)
        return self.paint.measure() if k < 0.75 else self.paint.other_ring() if k < 0.88 else self.paint.coloured_disc()

    def new_board(self):
        return self.rng.choice(self.boards) if self.boards and self.rng.random() < 0.6 else self.paint.board()

    def new_plate(self, kind):
        fit = [a for a in self.plates if a.value == PLATES.index(kind)]
        return self.rng.choice(fit) if fit and self.rng.random() < 0.45 else self.paint.plate(kind)
