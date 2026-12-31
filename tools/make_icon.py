#!/usr/bin/env python3
"""Creates the program icon "SFA Remastered" (packaging/icon) and the sky of the launcher (apps/launcher/stars.png).

Everything is drawn here: starry sky from random numbers, lettering in SFA Michroma Bold (OFL). From 256 pixels up REMASTERED stands
below SFA. The program icon is a full square without a frame. macOS gets a rounded one with margin (sfa.icns, there
REMASTERED from 128 pixels up), the launcher the same without REMASTERED (plain-256). Needs numpy, Pillow, fonttools and playwright (Chromium).
Usage: python3 tools/make_icon.py
"""
import base64, io, os, struct
import numpy as np
from PIL import Image
from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from playwright.sync_api import sync_playwright

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
OUT = os.path.join(ROOT, 'packaging', 'icon')
FONT = TTFont(os.path.join(ROOT, 'Remaster/fonts/sfa-michroma/sfa-michroma-bold.ttf'))
GLYPHS, CMAP = FONT.getGlyphSet(), FONT.getBestCmap()


def sky(w, h, n, seed, size, bright=1.0, clear=()):
    """Black sky: many faint and few bright stars, hardly any colour. size: star radius in pixels of the result (computed at four times the size),
    clear: rectangles (x0, y0, x1, y1) in fractions that stay free for lettering"""
    r, q = np.random.default_rng(seed), 4
    x, y = r.uniform(0, w * q, n), r.uniform(0, h * q, n)
    f = np.minimum(.10 * bright * (1 - r.random(n)) ** (-1 / 1.1), 6.0)
    tint = np.array([[1, .86, .72], [1, .95, .88], [1, 1, 1], [.88, .93, 1]])[r.choice(4, n, p=[.15, .3, .35, .2])]
    reach = int(np.ceil(4 * size * q * 2.2))
    img, g = np.zeros((h * q, w * q, 3), 'float32'), np.arange(-reach, reach + 1)
    for a, b, c, t in zip(x, y, f, tint):
        if any(x0 < a / (w * q) < x1 and y0 < b / (h * q) < y1 for x0, y0, x1, y1 in clear):
            continue
        s = size * q * (.72 + .28 * np.sqrt(c))
        X, Y = int(a) + g, int(b) + g
        k = np.exp(-((X - a)[None] ** 2 + (Y - b)[:, None] ** 2) / (2 * s * s))
        mx, my = (X >= 0) & (X < w * q), (Y >= 0) & (Y < h * q)
        img[np.ix_(Y[my], X[mx])] += c * k[np.ix_(my, mx)][..., None] * t
    img = img.reshape(h, q, w, q, 3).mean((1, 3))
    return Image.fromarray((np.clip(1 - np.exp(-1.6 * img), 0, 1) ** (1 / 2.2) * 255).astype('uint8'))


def icon_sky(size):
    """The smaller the icon, the fewer and relatively larger, brighter the stars, so that they stay visible; none at 16"""
    buf = io.BytesIO()
    sky(size, size, max(0, round(.45 * size) - 7 if size <= 64 else round(.36 * size)), 21, .42 + size / 1300, 1 + 30 / size, [(0, .3, 1, .7)] if size <= 64 else ()).save(buf, 'PNG')
    return 'data:image/png;base64,' + base64.b64encode(buf.getvalue()).decode()


def line(text, track=0):
    def draw(pen):
        x = 0
        for c in text:
            g = GLYPHS[CMAP[ord(c)]]
            g.draw(TransformPen(pen, (1, 0, 0, 1, x, 0)))
            x += g.width + track
    b, p = BoundsPen(GLYPHS), SVGPathPen(GLYPHS)
    draw(b)
    draw(p)
    return p.getCommands(), b.bounds


def words(lines, width, gap=44):
    """Lines below each other, visible edges exactly equally wide, centred together"""
    scale = [width / (b[2] - b[0]) for _, b in lines]
    heights = [(b[3] - b[1]) * k for (_, b), k in zip(lines, scale)]
    y, out = 512 - (sum(heights) + gap * (len(lines) - 1)) / 2, ''
    for (d, b), k, h in zip(lines, scale, heights):
        out += f'<path transform="translate({512 - width / 2 - b[0] * k:.2f} {y + b[3] * k:.2f}) scale({k:.5f} {-k:.5f})" d="{d}" fill="#f4f4f4"/>'
        y += h + gap
    return out


def svg(size, stars, text, rounded=False):
    """Full square, or for macOS and the launcher a rounded one with a frame and a transparent margin"""
    clip = '<defs><clipPath id="k"><rect x="100" y="100" width="824" height="824" rx="185"/></clipPath></defs>' if rounded else ''
    frame = '<rect x="106" y="106" width="812" height="812" rx="179" fill="none" stroke="#8a93a3" stroke-width="12"/>' if rounded else ''
    clipped = ' clip-path="url(#k)"' if rounded else ''
    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" viewBox="0 0 1024 1024">{clip}'
            f'<g{clipped}><rect width="1024" height="1024"/>'
            f'<image href="{stars}" width="1024" height="1024"/></g>{frame}{text}</svg>')


def main():
    os.makedirs(OUT, exist_ok=True)
    sky(2400, 1520, 900, 8, .8, clear=[(.02, .05, .48, .19), (.02, .82, .44, .9)]).save(os.path.join(ROOT, 'apps/launcher/stars.png'), optimize=True)
    big, short = words([line('SFA'), line('REMASTERED', 30)], 800), words([line('SFA')], 800)
    jobs = {f'sfa-{s}': svg(s, icon_sky(s), big if s >= 256 else short) for s in (16, 32, 48, 64, 128, 256, 512, 1024)}
    jobs['plain-256'] = svg(256, icon_sky(256), words([line('SFA')], 640), rounded=True)   # launcher
    big_mac, short_mac = words([line('SFA'), line('REMASTERED', 30)], 640), words([line('SFA')], 640)
    jobs |= {f'mac-{s}': svg(s, icon_sky(s), big_mac if s >= 128 else short_mac, rounded=True) for s in (16, 32, 64, 128, 256, 512, 1024)}   # only in sfa.icns
    with sync_playwright() as p:
        page = p.chromium.launch().new_page(viewport={'width': 1024, 'height': 1024})
        for name, s in jobs.items():
            page.set_content('<style>*{margin:0}svg{display:block}</style>' + s)
            page.wait_for_timeout(150)
            page.locator('svg').screenshot(path=os.path.join(OUT, name + '.png'), omit_background=True)
    png = {}
    for name in jobs:
        f = os.path.join(OUT, name + '.png')
        Image.open(f).convert('RGBA').save(f, optimize=True)
        png[name] = open(f, 'rb').read()
        if name.startswith('mac-'):
            os.remove(f)
    sizes = (16, 32, 48, 64, 128, 256)   # Windows: ICO with PNG entries
    head, at = struct.pack('<3H', 0, 1, len(sizes)), 6 + 16 * len(sizes)
    for s in sizes:
        d = png[f'sfa-{s}']
        head += struct.pack('<4B2H2I', s % 256, s % 256, 0, 0, 1, 32, len(d), at)
        at += len(d)
    open(os.path.join(OUT, 'sfa.ico'), 'wb').write(head + b''.join(png[f'sfa-{s}'] for s in sizes))
    icns = b''.join(t + struct.pack('>I', len(png[f'mac-{s}']) + 8) + png[f'mac-{s}'] for t, s in (   # macOS
        (b'icp4', 16), (b'icp5', 32), (b'ic11', 32), (b'ic12', 64), (b'ic07', 128), (b'ic08', 256), (b'ic13', 256), (b'ic09', 512), (b'ic14', 512), (b'ic10', 1024)))
    open(os.path.join(OUT, 'sfa.icns'), 'wb').write(b'icns' + struct.pack('>I', len(icns) + 8) + icns)


if __name__ == '__main__':
    main()
