"""Pictures of rectangular boards: town signs (310, 311) and everything that is taken for one.

German town signs are yellow with a black frame. Entry: the name, often with the district below. End: the name
crossed out in red, usually in the lower half, with the next place and an arrow above it. Direction signs,
diversions, boards of road works, lorries, vans and advertising use the same yellow, neighbouring countries the
same layout in other colours.
"""
import random
import re

import cv2
import numpy as np
from PIL import Image, ImageDraw

from artwork import Art, Painter, Stock, official_pictures

ENTRY, END, ELSE = range(3)
WIDE = 384             # pixels of a drawing
INK = (12, 12, 12, 255)

REAL = '''Aachen Augsburg Bamberg Bayreuth Berlin Bielefeld Bochum Bonn Bottrop Braunschweig Bremen Bremerhaven Chemnitz Coburg Cottbus Cuxhaven
Darmstadt Dessau Detmold Dortmund Dresden Duisburg Düren Düsseldorf Eisenach Emden Erfurt Erlangen Essen Esslingen Flensburg Frankfurt Freiburg Fulda
Fürth Gelsenkirchen Gera Gießen Görlitz Göttingen Greifswald Gütersloh Hagen Halle Hamburg Hameln Hamm Hanau Hannover Heidelberg Heilbronn Herford
Herne Hildesheim Hof Ingolstadt Jena Kaiserslautern Karlsruhe Kassel Kempten Kiel Koblenz Köln Konstanz Krefeld Landshut Leipzig Leverkusen Lindau
Lingen Lübeck Lüneburg Magdeburg Mainz Mannheim Marburg Meißen Memmingen Minden Moers München Münster Neuss Nordhausen Nürnberg Oberhausen Offenburg
Oldenburg Osnabrück Paderborn Passau Pforzheim Pirna Plauen Potsdam Ratingen Regensburg Remscheid Reutlingen Rosenheim Rostock Saarbrücken Schweinfurt
Schwerin Siegen Soest Solingen Speyer Stade Stralsund Straubing Stuttgart Suhl Trier Tübingen Ulm Velbert Verden Weimar Wesel Wetzlar Wiesbaden
Wilhelmshaven Wismar Witten Wittenberg Wolfsburg Worms Wuppertal Würzburg Zwickau Husum Au Buch Aue Ried Ense Wedel Lahr Selm Celle'''.split()
BEGIN = ['Ober', 'Unter', 'Nieder', 'Neu', 'Alt', 'Groß', 'Klein', 'Hohen', 'Wald', 'Stein', 'Hirsch', 'Eich', 'Buch', 'Linden', 'Schön', 'Mühl', 'Wolf',
         'Frieden', 'Kalt', 'Berg', 'Heid', 'Rot', 'Schwarz', 'Weiß', 'Grün', 'Königs', 'Bischofs', 'Kirch', 'Markt', 'Diet', 'Hatten', 'Bett', 'Gers',
         'Will', 'Rein', 'Hers', 'Ebers', 'Egg', 'Tann', 'Birken', 'Erl', 'Fisch', 'Haber', 'Imm', 'Kessel', 'Lauter', 'Mengers', 'Otters', 'Pfaffen',
         'Ram', 'Sieg', 'Traut', 'Ulrich', 'Volk', 'Wies', 'Zell', 'Brei', 'Dorn', 'Gold', 'Harz', 'Lud', 'Mar', 'Ross', 'Sulz', 'Wein']
MIDDLE = ['', '', '', '', '', 'en', 'er', 'el', 's']
END_OF = ['hausen', 'heim', 'dorf', 'burg', 'berg', 'bach', 'feld', 'stadt', 'ingen', 'au', 'stedt', 'leben', 'rode', 'hofen', 'kirchen', 'büttel', 'ow',
          'itz', 'in', 'thal', 'see', 'brück', 'stein', 'wald', 'reuth', 'weiler', 'born', 'bronn', 'furt', 'hagen', 'horst', 'loh', 'moor', 'scheid', 'um']
AROUND = ['am See', 'an der Aue', '/ Harz', 'im Tal', '(Oder)', 'a. d. Weser', 'bei Kiel', '- Süd', '- Nord', '-West', 'im Moos', 'am Berg', 'i. Holst.']


def place_name(rng):
    r = rng.random()
    if r < 0.3:
        return rng.choice(REAL)
    name = rng.choice(BEGIN) + rng.choice(MIDDLE) + rng.choice(END_OF)
    if r > 0.88:
        name = rng.choice(['Bad ', 'Sankt ', 'St. ', 'Groß ', 'Klein ', 'Alt ', 'Neu ', 'Markt ']) + name
    elif r > 0.80:
        name += rng.choice(['-', ' - ']) + rng.choice(BEGIN) + rng.choice(END_OF)
    return name


class Boards(Painter):
    """Every method gives one picture with its class. Sizes in metres (`tall`) are used by the drives with drawn signs."""

    def art(self, picture, kind, name, tall=0.65):
        a = Art(np.array(picture), kind, name=name)
        a.tall = tall
        return a

    def yellow(self):
        r = self.rng
        k = r.random()
        if k < 0.6:                                            # traffic yellow, new to faded
            return r.randint(228, 255), r.randint(172, 212), r.randint(0, 45), 255
        if k < 0.85:                                           # as cameras with warm white balance see it
            return r.randint(235, 255), r.randint(140, 180), r.randint(0, 40), 255
        return r.randint(225, 255), r.randint(200, 232), r.randint(30, 120), 255

    def sheet(self, w, h, ground, frame=INK, round_off=None, line=None, inset=None):
        """Board with a frame line that is slightly inside the edge."""
        r = self.rng
        p = Image.new('RGBA', (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        q = r.choice([0, 6, 12, 18]) if round_off is None else round_off
        d.rounded_rectangle([0, 0, w - 1, h - 1], radius=q, fill=ground)
        if r.random() < 0.2:                                   # metal profile around the board
            g = r.randint(90, 200)
            d.rounded_rectangle([0, 0, w - 1, h - 1], radius=q, outline=(g, g, g, 255), width=r.randint(2, 6))
        line = r.randint(4, 10) if line is None else line
        inset = r.randint(4, 11) if inset is None else inset
        if frame and line:
            d.rounded_rectangle([inset, inset, w - 1 - inset, h - 1 - inset], radius=q, outline=frame, width=line)
        return p, d, inset + line

    def lines(self, p, rows, box, ink, font):
        """rows: [(text, share of the height, share of the width)], centred, with air between them."""
        x0, y0, x1, y1 = box
        total = sum(s for _, s, _ in rows)
        y = y0
        for text, share, wide in rows:
            h = (y1 - y0) * share / total
            m = (x1 - x0) * (1 - wide) / 2
            if text:
                self.text(p, text, (x0 + m, y + 0.13 * h, x1 - m, y + 0.87 * h), ink, font, self.rng.randint(0, 3))
            y += h

    def name_rows(self, main=None):
        """Name of the town with the lines of district, county and so on."""
        r = self.rng
        name = main or place_name(r)
        if len(name) > 12 and r.random() < 0.5 and re.search('[ -]', name):
            a, b = re.split(r'(?<=[ -])', name, maxsplit=1)
            rows = [(a.strip(), 1.0, r.uniform(0.6, 1.0)), (b, 1.0, r.uniform(0.6, 1.0))]
        else:
            rows = [(name, r.uniform(1.0, 1.4), r.uniform(0.62, 1.0) if len(name) > 5 else r.uniform(0.35, 0.7))]
        if r.random() < 0.1:
            rows.append((r.choice(AROUND), 0.7, r.uniform(0.3, 0.6)))
        small = lambda: r.uniform(0.38, 0.62)
        if r.random() < 0.22:
            rows.insert(0, (r.choice(['Stadt', 'Gemeinde', 'Markt', 'Kreisstadt', 'Hansestadt', 'Landeshauptstadt', 'Universitätsstadt', 'Große Kreisstadt',
                                      'Stadt ' + place_name(r)]), small(), r.uniform(0.3, 0.8)))
        for _ in range(r.choice([0, 0, 1, 1, 1, 2, 2, 3])):
            rows.append((r.choice(['Kreis {}', 'Kreis {}', 'Landkreis {}', 'Landkreis {}', 'Kr. {}', 'Lkr. {}', 'Stadt {}', 'Gemeinde {}', 'Ortsteil {}', 'OT {}',
                                   'Bezirk {}', 'Reg.-Bez. {}', 'Stadtteil {}', 'Amt {}', 'Samtgemeinde {}', '{}', 'VG {}']).format(place_name(r)),
                         small(), r.uniform(0.45, 0.95)))
        return rows

    def entry(self, ground=None, ink=INK, frame=INK, kind=ENTRY, name='entry'):
        r = self.rng
        h = round(WIDE / (r.gauss(1.54, 0.04) if r.random() < 0.8 else r.uniform(1.3, 1.9)))
        p, d, m = self.sheet(WIDE, h, ground or self.yellow(), frame)
        m += r.randint(8, 22)
        rows = self.name_rows()
        if len(rows) == 1:                                     # a single name fills not more than half of the board
            q = (h - 2 * m) * r.uniform(0.0, 0.28)
            box = (m, m + q, WIDE - m, h - m - q)
        else:
            box = (m, m, WIDE - m, h - m)
        self.lines(p, rows, box, ink, self.pick_font(0.8))
        return self.art(p, kind, name)

    def red_bar(self, p, box, wide, text_below=True, colour=None):
        """Diagonal from the lower left to the upper right corner of the box."""
        r = self.rng
        x0, y0, x1, y1 = box
        big = Image.new('RGBA', (p.width, p.height), (0, 0, 0, 0))
        d = ImageDraw.Draw(big)
        red = colour or (r.randint(170, 230), r.randint(5, 50), r.randint(10, 60), 255)
        n = np.array([y1 - y0, x1 - x0], float)
        n /= np.hypot(*n)
        a, b = np.array([x0, y1]) + n * [1, -1] * 0, np.array([x1, y0])
        o = n * wide / 2
        t = (b - a) / np.hypot(*(b - a)) * 2 * wide            # longer than the box, then cut off
        d.polygon([tuple(a - t - o), tuple(b + t - o), tuple(b + t + o), tuple(a - t + o)], fill=red)
        mask = Image.new('L', p.size, 0)
        ImageDraw.Draw(mask).rectangle([x0, y0, x1, y1], fill=255)
        p.paste(big, (0, 0), Image.fromarray(np.minimum(np.array(big)[..., 3], np.array(mask))))

    def up_arrow(self, d, x, y, size, ink):
        w = size * self.rng.uniform(0.10, 0.18)
        d.rectangle([x - w / 2, y - size * 0.35, x + w / 2, y + size / 2], fill=ink)
        q = size * self.rng.uniform(0.25, 0.4)
        if self.rng.random() < 0.6:
            d.polygon([(x, y - size / 2), (x - q, y - size * 0.05), (x + q, y - size * 0.05)], fill=ink)
        else:
            d.line([(x - q, y - size * 0.1), (x, y - size / 2 + w / 2), (x + q, y - size * 0.1)], fill=ink, width=max(2, round(w)))

    def end(self, ground=None, ink=INK, frame=INK, kind=END, name='end'):
        r = self.rng
        h = round(WIDE / (r.gauss(1.54, 0.04) if r.random() < 0.8 else r.uniform(1.3, 1.9)))
        ground = ground or self.yellow()
        p, d, m = self.sheet(WIDE, h, ground, frame)
        font = self.pick_font(0.8)
        top = m
        if r.random() < 0.72:                                  # upper half: where the road leads
            line = r.randint(4, 9)
            cut = round(h * r.uniform(0.44, 0.56))
            if r.random() < 0.3:                               # white: a place of the same community
                g = r.randint(225, 255)
                d.rectangle([m, m, WIDE - m, cut], fill=(g, g, g, 255))
            d.rectangle([m - 1, cut, WIDE - m, cut + line], fill=ink)
            q = r.randint(8, 16)
            x0, x1 = m + q, WIDE - m - q
            empty = r.random() < 0.1
            if not empty and r.random() < 0.9:
                tall = (cut - m) * r.uniform(0.55, 0.8)
                left = r.random() < 0.35
                self.up_arrow(d, x0 + tall * 0.35 if left else x1 - tall * 0.35, (m + cut) / 2, tall, ink)
                x0, x1 = (x0 + tall * 0.9, x1) if left else (x0, x1 - tall * 0.9)
            km = f"{r.choice([r.randint(1, 9), r.randint(1, 25), r.choice(['0,5', '1,5', '2,5', '3,5'])])} km"
            k = r.random()
            if k < 0.45:
                rows = [(place_name(r), 1.0, r.uniform(0.7, 1.0)), (km, 0.7, r.uniform(0.25, 0.5))]
            elif k < 0.7:
                rows = [(place_name(r) + ' ' + km, 1.0, 1.0)]
            else:
                rows = [(place_name(r), 1.0, r.uniform(0.6, 1.0))]
            if not empty:
                self.lines(p, rows, (x0, m + 5, x1, cut - 4), ink, font)
            top = cut + line
            crossed = [(place_name(r), 1.0, r.uniform(0.6, 1.0))]
            if r.random() < 0.2:
                crossed.append(('Kreis ' + place_name(r), 0.5, r.uniform(0.4, 0.8)))
        else:
            crossed = self.name_rows()[:3]
        q = r.randint(6, 16)
        self.lines(p, crossed, (m + q, top + q // 2, WIDE - m - q, h - m - q // 2), ink, font)
        self.red_bar(p, (m, top, WIDE - m, h - m), (h - top) * r.uniform(0.13, 0.3))
        return self.art(p, kind, name)

    # -- other countries: same layout, no yellow -------------------------------------------------
    def foreign(self):
        r = self.rng
        make = self.entry if r.random() < 0.6 else self.end
        white, blue, green = (255, 255, 255, 255), (10, r.randint(50, 100), r.randint(140, 200), 255), (0, r.randint(90, 130), r.randint(50, 90), 255)
        kind = r.randrange(5)
        if kind == 0:                                          # Austria
            return make(white, INK, blue, ELSE, 'foreign')
        if kind == 1:                                          # France, Italy, Spain
            return make(white, INK, (200, 20, 35, 255) if r.random() < 0.7 else INK, ELSE, 'foreign')
        if kind == 2:                                          # Netherlands, Switzerland
            return make(blue, white, white, ELSE, 'foreign')
        if kind == 3:                                          # Poland, Sweden: green or blue place names
            return make(green, white, white, ELSE, 'foreign')
        return make(white, INK, INK, ELSE, 'foreign')

    def hamlet(self):
        """Sign 385: green, a place without a limit."""
        r = self.rng
        h = round(WIDE * r.uniform(0.3, 0.55))
        yellow = (255, r.randint(205, 235), r.randint(30, 90), 255)
        p, _, m = self.sheet(WIDE, h, (0, r.randint(85, 125), r.randint(40, 80), 255), yellow)
        self.lines(p, [(place_name(r), 1.0, r.uniform(0.6, 0.95))], (m + 12, m + 8, WIDE - m - 12, h - m - 8), yellow, self.pick_font(0.8))
        return self.art(p, ELSE, 'hamlet', 0.35)

    # -- yellow boards ---------------------------------------------------------------------------
    def turn_arrow(self, d, x, y, size, ink, turn=None):
        turn = self.rng.choice([0, 180, -90, -90, -45, -135]) if turn is None else turn
        c, s = np.cos(np.radians(turn)), np.sin(np.radians(turn))
        w = self.rng.uniform(0.16, 0.28)
        shape = [(-1, -w), (0.25, -w), (0.05, -0.75), (0.4, -0.75), (1, 0), (0.4, 0.75), (0.05, 0.75), (0.25, w), (-1, w)]
        k = size / 2
        d.polygon([(x + k * (a * c - b * s), y + k * (a * s + b * c)) for a, b in shape], fill=ink)

    def number_box(self, d, p, x, y, h, ink, ground):
        w = h * self.rng.uniform(1.3, 1.9)
        d.rounded_rectangle([x, y, x + w, y + h], radius=h * 0.2, outline=ink, width=max(2, round(h * 0.09)), fill=ground)
        self.text(p, str(self.rng.randint(1, 499)), (x + 0.15 * w, y + 0.2 * h, x + 0.85 * w, y + 0.8 * h), ink)
        return w

    def table(self):
        """434, 436: rows with arrow, number of the road, places and distances."""
        r = self.rng
        rows = r.choice([1, 2, 2, 3, 3, 4])
        high = r.randint(62, 110)
        ground = self.yellow()
        h = rows * high + 12
        p, d, m = self.sheet(WIDE, h, ground, line=r.randint(3, 6), inset=r.randint(3, 7))
        font = self.pick_font(0.8)
        for i in range(rows):
            y = m + i * (h - 2 * m) / rows
            t = (h - 2 * m) / rows
            if i and r.random() < 0.8:
                d.rectangle([m, y - 1, WIDE - m, y + r.randint(1, 4)], fill=INK)
            left = r.random() < 0.65
            size = min(t * r.uniform(0.5, 0.75), 62)
            if r.random() < 0.95:
                self.turn_arrow(d, m + 10 + size / 2 if left else WIDE - m - 10 - size / 2, y + t / 2, size, INK, None if rows == 1 else r.choice([-90, 180] if left else [0, 0, -45]))
            x0, x1 = (m + size + 24, WIDE - m - 10) if left else (m + 10, WIDE - m - size - 24)
            if r.random() < 0.35:
                x0 += self.number_box(d, p, x0, y + t * 0.28, t * 0.44, INK, ground) + 10
            two = r.random() < 0.45
            for k in range(1 + two):
                a, b = y + t * (0.12 + 0.4 * k if two else 0.22), y + t * (0.48 + 0.4 * k if two else 0.78)
                far = r.random() < 0.55
                self.text(p, place_name(r), (x0, a, x1 - (66 if far else 0), b), INK, font)
                if far:
                    self.text(p, f'{r.randint(1, 190)} km', (x1 - 60, a + 0.1 * (b - a), x1, b), INK, font)
        return self.art(p, ELSE, 'table', 0.42 * rows)

    def distances(self):
        """453 on a yellow ground: places with their distance, no arrow."""
        r = self.rng
        rows = r.choice([1, 2, 2, 3])
        ground = self.yellow()
        h = rows * r.randint(66, 95) + r.choice([24, 24, 80])
        p, d, m = self.sheet(WIDE, h, ground)
        font = self.pick_font(0.8)
        y = m + 6
        if h - rows * 95 > 40:
            self.number_box(d, p, WIDE / 2 - 34, y, 40, INK, ground)
            y += 48
        t = (h - m - 6 - y) / rows
        for i in range(rows):
            self.text(p, place_name(r), (m + 12, y + i * t + 0.14 * t, WIDE - m - 112, y + i * t + 0.86 * t), INK, font)
            self.text(p, f'{r.randint(1, 190)} km', (WIDE - m - 98, y + i * t + 0.18 * t, WIDE - m - 10, y + i * t + 0.86 * t), INK, font)
        return self.art(p, ELSE, 'distances', 0.45 * rows)

    def plan(self):
        """438, 439, 442: map of the next junction."""
        r = self.rng
        h = round(WIDE * r.uniform(0.6, 1.35))
        ground = self.yellow()
        p, d, m = self.sheet(WIDE, h, ground, line=r.randint(3, 6))
        x, y0, y1 = WIDE * r.uniform(0.3, 0.7), m + h * r.uniform(0.2, 0.35), h - m - 10
        w = r.randint(10, 20)
        d.line([x, y0 + 20, x, y1], fill=INK, width=w)
        d.polygon([(x - 1.6 * w, y0 + 30), (x + 1.6 * w, y0 + 30), (x, y0)], fill=INK)
        for side in r.choice([(-1,), (1,), (-1, 1)]):
            y = h * r.uniform(0.5, 0.75)
            to = x + side * WIDE * r.uniform(0.15, 0.26)
            d.line([x, y, to, y - r.choice([0, 0, 40])], fill=INK, width=w)
            self.turn_arrow(d, to, y - (0 if r.random() < 0.7 else 40), 3.6 * w, INK, 0 if side > 0 else 180)
            self.text(p, place_name(r), (m + 8, y - 0.24 * h, x - 1.6 * w, y - 0.12 * h) if side < 0 else (x + 1.6 * w, y - 0.24 * h, WIDE - m - 8, y - 0.12 * h), INK)
        self.text(p, place_name(r), (m + 30, m + 6, WIDE - m - 30, m + 0.15 * h), INK)
        return self.art(p, ELSE, 'plan', r.uniform(1.2, 2.5))

    def pointer(self):
        """415, 418, 419, 454: board with a tip."""
        r = self.rng
        h = round(WIDE * r.uniform(0.17, 0.32))
        tip = h * r.uniform(0.35, 0.6)
        ground = self.yellow()
        p = Image.new('RGBA', (WIDE, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(p)
        left = r.random() < 0.5
        for q, c in ((0, ground), (5, INK), (5 + r.randint(4, 7), ground)):
            shape = [(q, q), (WIDE - tip - q * 0.4, q), (WIDE - 1.5 * q, h / 2), (WIDE - tip - q * 0.4, h - q), (q, h - q)]
            d.polygon([(WIDE - x, y) for x, y in shape] if left else shape, fill=c)
        box = (tip + 6, 14, WIDE - 18, h - 14) if left else (18, 14, WIDE - tip - 6, h - 14)
        k = r.random()
        if k < 0.35:
            self.text(p, r.choice(['Umleitung', 'Umleitung', 'Umleitung', 'U', 'Industriegebiet', 'Baustelle']), box, INK)
        elif k < 0.7:
            self.text(p, place_name(r) + f' {r.randint(1, 60)} km', box, INK)
        else:
            half = (box[1] + box[3]) / 2
            for a, b in ((box[1], half - 2), (half + 2, box[3])):
                self.text(p, place_name(r) + f' {r.randint(1, 60)} km', (box[0], a, box[2], b), INK)
        return self.art(p, ELSE, 'pointer', 0.4)

    def diversion(self, real_end=False):
        """455, 457: "U 3", "Umleitung", their end crossed out like the end of a town. `real_end`: 457.2 as it stands at the
        roads, one word, three times as wide as high. The finder takes it for the lower half of the end of a town."""
        r = self.rng
        k = 0.0 if real_end else r.random()
        ground = self.yellow()
        if k < 0.35:                                           # word, mostly crossed out
            ended = real_end or r.random() < 0.7
            h = round(WIDE * (r.uniform(0.27, 0.4) if real_end else r.uniform(0.25, 0.68 if ended else 0.45)))
            p, d, m = self.sheet(WIDE, h, ground)
            rows = [('Umleitung', 1.0, r.uniform(0.75, 1.0))] if real_end else [(r.choice(['Umleitung'] * 6 + ['Umleitung U 5', 'Umleitungsende', 'Baustelle', 'Umleitung LKW']), 1.0, r.uniform(0.75, 1.0))]
            if h > 0.5 * WIDE and r.random() < 0.5:
                rows.append((r.choice(['für LKW', 'Ende', 'Zentrum', 'Richtung ' + place_name(r), place_name(r)]), 0.7, r.uniform(0.4, 0.8)))
            self.lines(p, rows, (m + 10, m + 6, WIDE - m - 10, h - m - 6), INK, self.pick_font(0.8))
            if ended:
                self.red_bar(p, (m, m, WIDE - m, h - m), h * r.uniform(0.12, 0.28))
            elif r.random() < 0.5:
                self.turn_arrow(d, WIDE / 2, h - m - 16, 30, INK)
            return self.art(p, ELSE, 'word', 0.4)
        h = round(WIDE * r.choice([r.uniform(1.2, 1.55), r.uniform(0.6, 1.1)]))
        p, d, m = self.sheet(WIDE, h, ground)
        self.text(p, r.choice(['U', 'U', f'U {r.randint(1, 99)}', f'U{r.randint(1, 99)}']), (m + 40, m + 20, WIDE - m - 40, h * 0.5), INK)
        if r.random() < 0.35:
            self.red_bar(p, (m, m, WIDE - m, h - m), WIDE * r.uniform(0.08, 0.16))
        else:
            self.turn_arrow(d, WIDE / 2, h * 0.73, h * 0.3, INK)
        return self.art(p, ELSE, 'diversion', 0.6)

    def works(self):
        """Board of road works: much text in letters of one size. Seldom as wide and high as a town sign, nobody could tell them apart."""
        r = self.rng
        h = round(WIDE * r.choices([r.uniform(0.3, 0.5), r.uniform(0.5, 0.85), r.uniform(0.85, 1.4)], [4, 2, 5])[0])
        ground = self.yellow() if r.random() < 0.8 else (255, 255, 255, 255)
        p, d, m = self.sheet(WIDE, h, ground)
        words = ['Vollsperrung', 'gesperrt', 'Achtung', 'Baustelle', 'Ortsdurchfahrt', 'frei bis Baustelle', 'Anlieger frei', 'ab 12.03.', 'von Mo. bis Fr.', 'Umleitung',
                 'ausgeschildert', 'Vorsicht', 'Stau', 'Strassenschäden', 'bitte folgen', 'Durchfahrt verboten', '7 - 17 Uhr', 'in 500 m', 'Bus', 'Ersatzhaltestelle',
                 'Winterdienst', 'Zufahrt', 'Parkplatz', 'Festplatz', 'Gewerbegebiet', 'Kfz über 7,5 t', 'nicht möglich', place_name(r), place_name(r), place_name(r)]
        rows = [(r.choice(words), r.uniform(0.85, 1.15), r.uniform(0.6, 1.0)) for _ in range(max(1, round(h / 62 + r.uniform(-0.3, 1))))]
        self.lines(p, rows, (m + 8, m + 6, WIDE - m - 8, h - m - 6), INK if r.random() < 0.9 else (190, 20, 30, 255), self.pick_font(0.6))
        if r.random() < 0.25:
            self.turn_arrow(d, WIDE * r.uniform(0.2, 0.8), h * r.uniform(0.3, 0.8), h * 0.3, INK)
        return self.art(p, ELSE, 'works', r.uniform(0.5, 1.4))

    def advert(self):
        """Advertising, lorries and vans: any text and shapes, often red on yellow, seldom with a frame."""
        r = self.rng
        h = round(WIDE * r.uniform(0.2, 1.2))
        ground = self.yellow() if r.random() < 0.7 else tuple(r.randint(0, 255) for _ in range(3)) + (255,)
        p, d, m = self.sheet(WIDE, h, ground, frame=r.choice([None, None, None, INK, (200, 20, 30, 255), (255, 255, 255, 255)]))
        any_ink = lambda: r.choice([(200, 20, 30, 255), (200, 20, 30, 255), INK, (10, 40, 130, 255), (0, 110, 60, 255), (255, 255, 255, 255)])
        for _ in range(r.randint(0, 3)):
            x, y, w, t = r.uniform(0, WIDE), r.uniform(0, h), r.uniform(20, 160), r.uniform(10, 0.5 * h + 12)
            k = r.randrange(3)
            box = [x - w / 2, y - t / 2, x + w / 2, y + t / 2]
            d.rectangle(box, fill=any_ink()) if k == 0 else d.ellipse(box, fill=any_ink()) if k == 1 else d.line(box, fill=any_ink(), width=r.randint(6, 40))
        words = ['DHL', 'POST', 'SALE', 'Neu', 'Markt', 'Getränke', 'Autohaus', 'Reifen', 'Service', 'Tel. 0123 456', 'ADAC', 'Netto', 'Mode', 'Möbel', 'Pizza', 'Döner', 'Bäckerei',
                 'TAXI', 'Bauhof', 'Spedition', 'Express', 'Logistik', '-50%', 'www.muster.de', 'Zirkus', 'Flohmarkt', 'Erdbeeren', 'Spargel', 'Wir stellen ein', 'Schrott', 'Strom']
        ink = any_ink()
        rows = [(r.choice(words), r.uniform(0.6, 1.4), r.uniform(0.4, 1.0)) for _ in range(r.randint(1, 3))]
        self.lines(p, rows, (m + 8, m + 4, WIDE - m - 8, h - m - 4), ink, self.pick_font(0.2))
        return self.art(p, ELSE, 'advert', r.uniform(0.5, 2.0))

    def small(self):
        """Street names, licence plates, numbers of roads."""
        r = self.rng
        k = r.randrange(3)
        if k == 0:
            h = round(WIDE * r.uniform(0.14, 0.26))
            ground, ink = r.choice([((250, 250, 250, 255), INK), ((10, 60, 150, 255), (255, 255, 255, 255)), (self.yellow(), INK), (self.yellow(), INK)])
            p, _, m = self.sheet(WIDE, h, ground, ink, line=r.choice([0, 3, 5]), inset=4)
            text = place_name(r) + r.choice(['er Straße', 'str.', 'weg', ' Weg', 'platz', 'gasse', 'allee'])
        elif k == 1:
            h = round(WIDE * 0.215)
            p, _, m = self.sheet(WIDE, h, (250, 195, 20, 255), INK, line=r.choice([0, 3]), inset=3)
            text = ''.join(r.choice('ABCDEFGHKLMNPRSTVXZ0123456789') for _ in range(6)) + r.choice(['', '-' + str(r.randint(1, 99))])
        else:
            h = round(WIDE * r.uniform(0.55, 0.75))
            p, _, m = self.sheet(WIDE, h, self.yellow(), INK)
            text = str(r.randint(1, 599))
        self.lines(p, [(text, 1, r.uniform(0.7, 0.95))], (m + 8, m + 4, WIDE - m - 8, h - m - 4), INK if k else ink, self.pick_font(0.7))
        return self.art(p, ELSE, 'small', 0.2 if k < 2 else 0.4)

    def plain(self):
        """Yellow or orange things without text: sheets, windows, containers, letter boxes."""
        r = self.rng
        h = round(WIDE * r.uniform(0.3, 1.3))
        p, d, _ = self.sheet(WIDE, h, self.yellow(), frame=r.choice([None, None, None, INK]))
        for _ in range(r.randint(0, 5)):
            x, y = r.uniform(0, WIDE), r.uniform(0, h)
            g = r.randint(0, 120)
            d.rectangle([x, y, x + r.uniform(3, 90), y + r.uniform(3, 60)], fill=(g, g, g, 255))
        return self.art(p, ELSE, 'plain', r.uniform(0.4, 1.5))


OFFICIAL_TOWN = {r'Zeichen_310': ENTRY, r'Zeichen_311': END}
OFFICIAL_ELSE = r'Zeichen_(385|386|401|41|42|43[468]|439|44[2359]|45[0-9]|460|224)|Bild_(4[1-7]|5[67])|Umleitung'


class BoardShop:
    """Hands out boards in useful proportions."""

    def __init__(self, svg_dir, font_dir, seed):
        self.rng = random.Random(seed)
        self.paint = Boards(font_dir, self.rng)
        self.official = {ENTRY: [], END: [], ELSE: []}
        for name, picture in official_pictures(svg_dir, WIDE):
            kind = next((k for rule, k in OFFICIAL_TOWN.items() if re.match(rule, name)), None)
            if kind is None and re.match(OFFICIAL_ELSE, name):
                kind = ELSE
            if kind is not None:
                self.official[kind].append(self.paint.art(picture, kind, name))
        self.town = Stock(self.new_town, 900, self.rng)
        self.other = Stock(self.new_other, 1200, self.rng)

    def new_town(self):
        r = self.rng
        kind = r.choice([ENTRY, END])
        if r.random() < 0.05:
            return r.choice(self.official[kind])
        return self.paint.entry() if kind == ENTRY else self.paint.end()

    def new_other(self):
        r, p = self.rng, self.paint
        make = r.choices([p.table, p.distances, p.plan, p.pointer, p.diversion, p.works, p.advert, p.small, p.plain, p.foreign, p.hamlet, p.lanes,
                          lambda: p.diversion(True), None], [16, 9, 6, 8, 13, 11, 10, 6, 4, 9, 4, 6, 16, 8])[0]
        art = make() if make else r.choice(self.official[ELSE])
        if art.name == 'lanes':
            art.kind, art.tall = ELSE, 1.6
        return art
