#!/usr/bin/env python3
"""Generates every PNG used by Rushline into ../assets (needs Pillow). Run: python3 tools/gen_assets.py"""
import math, os, random
from PIL import Image, ImageDraw, ImageFilter, ImageChops

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets')
os.makedirs(OUT, exist_ok=True)
K = 4  # supersampling for sprites


def save(im, name, size=None):
    if size:
        im = im.resize(size, Image.LANCZOS)
    im.save(os.path.join(OUT, name))


def tint(im, rgb):
    r, g, b, a = im.split()
    ch = [c.point(lambda v, m=m: v * m // 255) for c, m in zip((r, g, b), rgb)]
    return Image.merge('RGBA', (*ch, a))


def squircle(cx, cy, a, b, n, taper=0.0, steps=240):
    top, bot = [], []
    for i in range(steps + 1):
        t = math.pi * i / steps
        c, s = math.cos(t), math.sin(t)
        x = cx + a * math.copysign(abs(c) ** (2 / n), c)
        y = b * abs(s) ** (2 / n)
        u = (x - (cx - a)) / (2 * a)
        k = 1 - taper * u * u
        top.append((x, cy - y * k)); bot.append((x, cy + y * k))
    return top + bot[::-1]


# --------------------------------------------------------------------- cars
# Cars face +x. Canvas 180x80 px == 4.5 x 2.0 m (40 px/m). Three layers per type:
#   under (wheels), body (grey-scale, tinted by the game), over (glass, lights, mirrors).
CARS = {
    'sedan': dict(cab=(0.30, 0.70), kind='sedan'),
    'hatch': dict(cab=(0.20, 0.72), kind='hatch'),
    'suv':   dict(cab=(0.18, 0.76), kind='suv'),
    'van':   dict(cab=(0.08, 0.80), kind='van'),
}


def make_car(name, cab, kind):
    W, H = 180 * K, 80 * K
    cx, cy = W / 2, H / 2
    a, b = W / 2 - 16, H / 2 - 30
    poly = squircle(cx, cy, a, b, 3.3, 0.12)
    mask = Image.new('L', (W, H), 0)
    ImageDraw.Draw(mask).polygon(poly, fill=255)

    # --- body ---
    grad = Image.new('RGBA', (W, H))
    gd = ImageDraw.Draw(grad)
    for y in range(H):
        t = max(0.0, min(1.0, (y - (cy - b)) / (2 * b)))
        v = int(160 + 90 * math.sin(math.pi * t))
        gd.line([(0, y), (W, y)], fill=(v, v, v, 255))
    body = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    body.paste(grad, (0, 0), mask)
    hl = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    hd = ImageDraw.Draw(hl)
    px0 = cx - a + cab[0] * 2 * a
    px1 = cx - a + cab[1] * 2 * a
    hd.ellipse([px1 - 10, cy - b * .62, cx + a - 40, cy - b * .12], fill=(255, 255, 255, 70))       # hood sheen
    hd.ellipse([cx - a + 40, cy - b * .62, px0 + 10, cy - b * .12], fill=(255, 255, 255, 50))       # boot sheen
    hl = hl.filter(ImageFilter.GaussianBlur(10))
    body = Image.alpha_composite(body, Image.composite(hl, Image.new('RGBA', (W, H), (0, 0, 0, 0)), mask))
    bd = ImageDraw.Draw(body)
    bd.line(poly + [poly[0]], fill=(105, 105, 110, 255), width=6)
    for x in (px1 + 18, px0 - 18):                                                                  # panel shut lines
        bd.line([(x, cy - b * .88), (x, cy + b * .88)], fill=(120, 120, 126, 255), width=3)
    if kind == 'van':
        for x in range(int(px0 + 30), int(px1 - 40), 56):
            bd.line([(x, cy - b * .78), (x, cy + b * .78)], fill=(150, 150, 156, 255), width=4)

    # --- over: glass, lights, mirrors ---
    over = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(over)
    gf = (0.065 if kind == 'van' else 0.085) * 2 * a
    gr = (0.05 if kind in ('van', 'suv') else 0.075) * 2 * a
    roofh = b * 0.80
    glass = (22, 30, 44, 255)
    od.polygon([(px1, cy - b * .88), (px1 - gf, cy - roofh), (px1 - gf, cy + roofh), (px1, cy + b * .88)], fill=glass)
    od.polygon([(px0, cy - b * .82), (px0 + gr, cy - roofh), (px0 + gr, cy + roofh), (px0, cy + b * .82)], fill=glass)
    for sgn in (-1, 1):
        y0, y1 = sorted((cy + sgn * roofh * 1.02, cy + sgn * b * .9))
        od.rectangle([px0 + gr + 8, y0, px1 - gf - 8, y1], fill=glass)
    sheen = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(sheen).polygon([(px1 - 6, cy - b * .8), (px1 - gf * .55, cy - b * .8), (px1 - gf * .95, cy + b * .5), (px1 - 6, cy + b * .5)], fill=(255, 255, 255, 55))
    over = Image.alpha_composite(over, sheen)
    od = ImageDraw.Draw(over)
    if kind == 'suv':
        for sgn in (-1, 1):
            od.line([(px0 + gr + 14, cy + sgn * roofh * .92), (px1 - gf - 14, cy + sgn * roofh * .92)], fill=(205, 207, 214, 255), width=7)
    for sgn in (-1, 1):
        od.ellipse([cx + a - 62, cy + sgn * b * .68 - 15, cx + a - 22, cy + sgn * b * .68 + 15], fill=(255, 246, 210, 255))
        od.ellipse([cx + a - 54, cy + sgn * b * .68 - 8, cx + a - 32, cy + sgn * b * .68 + 8], fill=(255, 255, 255, 255))
        od.rounded_rectangle([cx - a + 4, cy + sgn * b * .62 - 18, cx - a + 28, cy + sgn * b * .62 + 18], 6, fill=(120, 22, 34, 255))
        od.ellipse([px1 + 4, cy + sgn * (b + 12) - 9, px1 + 38, cy + sgn * (b + 12) + 9], fill=(40, 42, 50, 255))   # mirrors
    od.rounded_rectangle([cx + a - 20, cy - 26, cx + a - 4, cy + 26], 5, fill=(30, 32, 38, 255))                    # grille

    # --- under: wheels ---
    under = Image.new('RGBA', (W, H), (0, 0, 0, 0))
    ud = ImageDraw.Draw(under)
    for wx in (cx - a * 0.60, cx + a * 0.58):
        for sgn in (-1, 1):
            y = cy + sgn * (b + 4)
            ud.rounded_rectangle([wx - 50, y - 19, wx + 50, y + 19], 14, fill=(20, 20, 24, 255))

    size = (180, 80)
    save(under, f'car_{name}_under.png', size)
    save(body, f'car_{name}_body.png', size)
    save(over, f'car_{name}_over.png', size)
    return under, body, over


# -------------------------------------------------------------------- trees
def make_tree(i):
    rnd = random.Random(100 + i)
    N = 160 * 3
    im = Image.new('RGBA', (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    blobs = []
    for _ in range(16):
        ang = rnd.uniform(0, 2 * math.pi); rad = rnd.uniform(0, N * .22)
        blobs.append((N / 2 + math.cos(ang) * rad, N / 2 + math.sin(ang) * rad, rnd.uniform(N * .13, N * .2)))
    for layer, (col, shrink, off) in enumerate([((54, 108, 72), 1.12, 6), ((74, 138, 92), 1.0, 0), ((104, 166, 114), .78, -10), ((138, 194, 140), .5, -18)]):
        for x, y, r in blobs:
            r2 = r * shrink
            d.ellipse([x - r2 + off, y - r2 + off, x + r2 + off, y + r2 + off], fill=col + (255,))
    for _ in range(28):
        x, y = rnd.uniform(N * .25, N * .7), rnd.uniform(N * .2, N * .65)
        d.ellipse([x - 5, y - 5, x + 5, y + 5], fill=(178, 220, 170, 180))
    save(im, f'tree_{i}.png', (160, 160))


# ---------------------------------------------------------------- rooftops
def box(d, x0, y0, x1, y1, fill, edge):
    d.rectangle([x0 + 5, y0 + 6, x1 + 5, y1 + 6], fill=(0, 0, 0, 70))
    d.rectangle([x0, y0, x1, y1], fill=fill, outline=edge, width=3)


def make_roof(i):
    N = 192 * 2
    rnd = random.Random(200 + i)
    im = Image.new('RGBA', (N, N), (205, 208, 214, 255)); d = ImageDraw.Draw(im)
    if i == 0:      # flat roof with HVAC units
        d.rectangle([0, 0, N - 1, N - 1], outline=(150, 154, 162, 255), width=16)
        d.rectangle([16, 16, N - 17, N - 17], outline=(232, 234, 238, 255), width=4)
        for _ in range(4):
            x, y = rnd.randint(40, N - 130), rnd.randint(40, N - 130)
            box(d, x, y, x + 80, y + 62, (226, 228, 232, 255), (140, 144, 152, 255))
            d.ellipse([x + 14, y + 10, x + 66, y + 52], fill=(80, 84, 94, 255)); d.ellipse([x + 33, y + 25, x + 47, y + 37], fill=(40, 42, 50, 255))
        d.rectangle([N - 120, 40, N - 50, 100], fill=(120, 170, 200, 255), outline=(60, 80, 100, 255), width=4)
    elif i == 1:    # pitched tile roof
        d.polygon([(0, 0), (N, 0), (N / 2, N / 2)], fill=(214, 180, 160, 255)); d.polygon([(0, N), (N, N), (N / 2, N / 2)], fill=(152, 118, 104, 255))
        d.polygon([(0, 0), (0, N), (N / 2, N / 2)], fill=(198, 160, 140, 255)); d.polygon([(N, 0), (N, N), (N / 2, N / 2)], fill=(170, 134, 118, 255))
        for k in range(1, 14):
            t = k / 14
            d.line([(N * t * .5, N * t * .5), (N - N * t * .5, N * t * .5)], fill=(0, 0, 0, 28), width=2)
            d.line([(N * t * .5, N - N * t * .5), (N - N * t * .5, N - N * t * .5)], fill=(0, 0, 0, 28), width=2)
        d.line([(0, 0), (N / 2, N / 2), (N, 0)], fill=(90, 70, 62, 255), width=5); d.line([(0, N), (N / 2, N / 2), (N, N)], fill=(90, 70, 62, 255), width=5)
        d.rectangle([N * .68, N * .2, N * .68 + 36, N * .2 + 44], fill=(110, 96, 90, 255), outline=(60, 50, 46, 255), width=4)
    elif i == 2:    # glass tower
        d.rectangle([0, 0, N - 1, N - 1], fill=(40, 58, 82, 255))
        for gx in range(0, N, 48):
            for gy in range(0, N, 48):
                v = rnd.randint(-14, 14)
                d.rectangle([gx + 3, gy + 3, gx + 45, gy + 45], fill=(54 + v, 84 + v, 118 + v, 255))
        d.rectangle([60, 60, N - 60, N - 60], fill=(200, 204, 212, 255), outline=(120, 126, 136, 255), width=6)
        d.ellipse([N / 2 - 70, N / 2 - 70, N / 2 + 70, N / 2 + 70], outline=(255, 255, 255, 255), width=8)
        d.line([(N / 2 - 30, N / 2 - 36), (N / 2 - 30, N / 2 + 36)], fill=(255, 255, 255, 255), width=8)
        d.line([(N / 2 + 30, N / 2 - 36), (N / 2 + 30, N / 2 + 36)], fill=(255, 255, 255, 255), width=8)
        d.line([(N / 2 - 30, N / 2), (N / 2 + 30, N / 2)], fill=(255, 255, 255, 255), width=8)
    else:           # sawtooth factory roof
        step = N // 6
        for k in range(6):
            d.rectangle([0, k * step, N, k * step + step * .62], fill=(196, 200, 208, 255))
            d.rectangle([0, k * step + step * .62, N, (k + 1) * step], fill=(142, 170, 190, 255))
            d.line([(0, k * step), (N, k * step)], fill=(120, 124, 132, 255), width=3)
        d.rectangle([0, 0, N - 1, N - 1], outline=(110, 114, 122, 255), width=10)
        box(d, N - 90, N - 100, N - 30, N - 40, (226, 228, 232, 255), (130, 134, 142, 255))
    save(im, f'roof_{i}.png', (192, 192))


# ------------------------------------------------------------ tiling ground
def tile_noise(size, base, amp, blur=0, seed=0):
    rnd = random.Random(seed)
    big = Image.effect_noise((size * 3, size * 3), amp)
    if blur:
        big = big.filter(ImageFilter.GaussianBlur(blur))
    n = big.crop((size, size, size * 2, size * 2))
    return Image.merge('RGB', [n.point(lambda v, c=c: max(0, min(255, int(c + (v - 128) * 1.0)))) for c in base])


def tileable_dots(im, n, size, colors, rmin, rmax, seed):
    rnd = random.Random(seed); d = ImageDraw.Draw(im, 'RGBA')
    for _ in range(n):
        x, y, r, c = rnd.uniform(0, size), rnd.uniform(0, size), rnd.uniform(rmin, rmax), rnd.choice(colors)
        for ox in (-size, 0, size):
            for oy in (-size, 0, size):
                d.ellipse([x - r + ox, y - r + oy, x + r + ox, y + r + oy], fill=c)


def make_tiles():
    S = 256
    # Daylight architectural asphalt: cool medium slate so light/colored routes and cars pop cleanly
    a = Image.blend(tile_noise(S, (92, 101, 116), 14, 0, 1), tile_noise(S, (92, 101, 116), 40, 7, 2), .55).convert('RGBA')
    tileable_dots(a, 650, S, [(255, 255, 255, 16), (30, 41, 59, 24), (148, 163, 184, 28)], .6, 1.5, 3)
    save(a, 'tile_asphalt.png')
    # Fresh sage park turf (light daylight green, desaturated)
    g = Image.blend(tile_noise(S, (186, 214, 188), 12, 0, 4), tile_noise(S, (186, 214, 188), 32, 8, 5), .5).convert('RGBA')
    tileable_dots(g, 900, S, [(154, 190, 158, 130), (206, 228, 206, 120), (132, 172, 138, 90)], 1.0, 2.2, 6)
    save(g, 'tile_grass.png')
    # Light architectural concrete pavement with crisp cool-slate paver lines
    p = Image.blend(tile_noise(S, (226, 232, 238), 10, 0, 7), tile_noise(S, (226, 232, 238), 24, 9, 8), .4).convert('RGBA')
    d = ImageDraw.Draw(p, 'RGBA')
    for k in range(0, S, 64):
        d.line([(k, 0), (k, S)], fill=(196, 205, 216, 160), width=2); d.line([(0, k), (S, k)], fill=(196, 205, 216, 160), width=2)
    save(p, 'tile_pavement.png')


# ------------------------------------------------------- signals / barrier
def make_signal(name, col):
    N = 48 * K
    im = Image.new('RGBA', (N, N), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    d.rounded_rectangle([8, 8, N - 8, N - 8], 30, fill=(248, 250, 252, 255), outline=(100, 116, 139, 255), width=8)
    d.ellipse([N / 2 - 56, N / 2 - 56, N / 2 + 56, N / 2 + 56], fill=col + (255,))
    d.ellipse([N / 2 - 32, N / 2 - 36, N / 2 + 10, N / 2 - 6], fill=(255, 255, 255, 110))
    save(im, f'signal_{name}.png', (48, 48))


def make_barrier():
    W, H = 280 * K, 56 * K
    im = Image.new('RGBA', (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    for x in (70, W - 70):
        d.rectangle([x - 8, H * .55, x + 8, H - 6], fill=(60, 64, 72, 255))
    bar = Image.new('RGBA', (W - 40, 110), (245, 245, 245, 255)); bd = ImageDraw.Draw(bar)
    for k in range(-2, 22):
        bd.polygon([(k * 80, 0), (k * 80 + 40, 0), (k * 80 + 40 - 40, 110), (k * 80 - 40, 110)], fill=(214, 45, 60, 255))
    m = Image.new('L', bar.size, 0); ImageDraw.Draw(m).rounded_rectangle([0, 0, bar.size[0] - 1, 109], 26, fill=255)
    im.paste(bar, (20, 30), m)
    d.rounded_rectangle([20, 30, W - 20, 140], 26, outline=(40, 40, 46, 255), width=6)
    for x in (60, W / 2, W - 60):
        d.ellipse([x - 18, 4, x + 18, 40], fill=(255, 176, 30, 255), outline=(120, 70, 0, 255), width=4)
    save(im, 'barrier.png', (280, 56))


def make_icon(sedan):
    N = 128
    bg = Image.new('RGBA', (N, N), (0, 0, 0, 0)); d = ImageDraw.Draw(bg)
    d.rounded_rectangle([0, 0, N - 1, N - 1], 26, fill=(244, 246, 248, 255), outline=(203, 213, 225, 255), width=3)
    d.line([(0, N * .5), (N, N * .5)], fill=(37, 88, 184, 255), width=4)
    under, body, over = sedan
    car = Image.alpha_composite(Image.alpha_composite(under, tint(body, (37, 88, 184))), over).resize((112, 50), Image.LANCZOS)
    bg.alpha_composite(car, (8, 39))
    save(bg, 'icon.png', (64, 64))


if __name__ == '__main__':
    sedan = None
    for n, p in CARS.items():
        layers = make_car(n, **p)
        if n == 'sedan':
            sedan = layers
    for i in range(3):
        make_tree(i)
    for i in range(4):
        make_roof(i)
    make_tiles()
    make_signal('red', (208, 42, 66)); make_signal('yellow', (217, 130, 12)); make_signal('green', (26, 148, 76))
    make_barrier()
    make_icon(sedan)
    print('assets written to', os.path.abspath(OUT))
