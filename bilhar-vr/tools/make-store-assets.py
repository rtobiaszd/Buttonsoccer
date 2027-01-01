#!/usr/bin/env python3
"""Gera screenshots, icone e capas da pagina do Bilhar VR.

Renderizador de software que replica a cena de app/src/main/cpp/main.cpp
(drawScene/drawTable/drawBalls/drawAim/drawPanel/drawShop), bilhar.hpp
(geometria, cores das bolas, formacao) e shop.hpp (catalogo da loja):
mesma geometria, cores, luz direcional (0.42 + 0.68*diff, luz
normalize(0.35,0.85,0.4)), gamma sRGB e fonte 3x5 de render.hpp.
Nao e foto de dentro do Quest: e a mesma cena renderizada neste ambiente,
como no futebol de botao (../tools/make-screenshots.py).

Uso: python3 bilhar-vr/tools/make-store-assets.py
Saida: bilhar-vr/store-assets/*.png
"""
import math
import os
import random

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'store-assets')
FONT_TTF = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
TITLE = 'Bilhar VR'

GAMMA = 0.4545
LIGHT = (0.35, 0.85, 0.4)
_ll = math.sqrt(sum(c * c for c in LIGHT))
LIGHT = tuple(c / _ll for c in LIGHT)
CLEAR = (0.05, 0.06, 0.09)

# Constantes do jogo (main.cpp / bilhar.hpp)
TABLE_Y, TABLE_Z = 0.80, -1.25
HALF_W, HALF_L, BALL_R, POCKET_R = 0.71, 1.42, 0.0286, 0.062
MENU_Z = -2.05

BALL_COLORS = [
    (0.96, 0.95, 0.92), (0.98, 0.80, 0.10), (0.10, 0.25, 0.85),
    (0.85, 0.10, 0.12), (0.45, 0.15, 0.65), (0.95, 0.45, 0.08),
    (0.08, 0.50, 0.25), (0.55, 0.12, 0.18), (0.08, 0.08, 0.09),
    (0.98, 0.80, 0.10), (0.10, 0.25, 0.85), (0.85, 0.10, 0.12),
    (0.45, 0.15, 0.65), (0.95, 0.45, 0.08), (0.08, 0.50, 0.25),
    (0.55, 0.12, 0.18),
]
CAROM_COLORS = {0: (0.96, 0.95, 0.92), 1: (0.98, 0.82, 0.15),
                2: (0.80, 0.08, 0.10)}
# kCueMaterials (bilhar.hpp): nome, custo, forca, precisao, efeito, cor
CUE_MATERIALS = [
    ('PLASTICO', 0, 30, 35, 25, (0.75, 0.78, 0.82)),
    ('MADEIRA', 150, 40, 45, 35, (0.62, 0.42, 0.24)),
    ('BRONZE', 400, 50, 52, 45, (0.72, 0.45, 0.25)),
    ('PRATA', 900, 58, 62, 55, (0.85, 0.87, 0.90)),
    ('OURO', 1800, 66, 70, 65, (0.95, 0.76, 0.25)),
    ('PLATINA', 3500, 74, 78, 74, (0.80, 0.88, 0.92)),
    ('DIAMANTE', 6500, 84, 88, 84, (0.65, 0.90, 0.98)),
    ('TITANIO', 11000, 95, 96, 95, (0.55, 0.58, 0.65)),
]
RARITY = ['COMUM', 'COMUM', 'INCOMUM', 'RARO', 'RARO', 'EPICO', 'EPICO',
          'LENDARIO']

FONT = {
    'A': 0b010101111101101, 'B': 0b110101110101110, 'C': 0b011100100100011,
    'D': 0b110101101101110, 'E': 0b111100110100111, 'F': 0b111100110100100,
    'G': 0b011100101101011, 'H': 0b101101111101101, 'I': 0b111010010010111,
    'J': 0b001001001101010, 'K': 0b101110100110101, 'L': 0b100100100100111,
    'M': 0b101111111101101, 'N': 0b101111111111101, 'O': 0b010101101101010,
    'P': 0b110101110100100, 'Q': 0b010101101110011, 'R': 0b110101110101101,
    'S': 0b011100010001110, 'T': 0b111010010010010, 'U': 0b101101101101111,
    'V': 0b101101101101010, 'W': 0b101101111111101, 'X': 0b101101010101101,
    'Y': 0b101101010010010, 'Z': 0b111001010100111,
    '0': 0b111101101101111, '1': 0b010110010010111, '2': 0b110001010100111,
    '3': 0b110001010001110, '4': 0b101101111001001, '5': 0b111100110001110,
    '6': 0b011100110101010, '7': 0b111001010010010, '8': 0b010101010101010,
    '9': 0b010101011001110, ' ': 0, '.': 0b000000000000010,
    ':': 0b000010000010000, '-': 0b000000111000000, '+': 0b000010111010000,
    '/': 0b001001010100100, '(': 0b001010010010001, ')': 0b100010010010100,
    '!': 0b010010010000010, '%': 0b101001010100101, "'": 0b010010000000000,
    '?': 0b110001010000010, '=': 0b000111000111000, '<': 0b001010100010001,
    '>': 0b100010001010100,
}


def sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])
def norm(a):
    l = math.sqrt(dot(a, a)) or 1.0
    return mul(a, 1.0 / l)


class Scene:
    """Lista de triangulos (verts, cor, iluminado?) em coords de mundo."""
    def __init__(self):
        self.tris = []

    def tri(self, a, b, c, color, lit=True):
        self.tris.append(((a, b, c), color, lit))

    def quad(self, a, b, c, d, color, lit=True):
        self.tri(a, b, c, color, lit)
        self.tri(a, c, d, color, lit)

    def box(self, pos, scale, color, rot_y=0.0):
        x, y, z = pos
        hx, hy, hz = scale[0] / 2, scale[1] / 2, scale[2] / 2
        cs, sn = math.cos(rot_y), math.sin(rot_y)
        p = []
        for dx in (-1, 1):
            for dy in (-1, 1):
                for dz in (-1, 1):
                    lx, lz = dx * hx, dz * hz
                    p.append((x + lx * cs + lz * sn, y + dy * hy,
                              z - lx * sn + lz * cs))
        faces = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1),
                 (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
        for f in faces:
            self.quad(p[f[0]], p[f[1]], p[f[2]], p[f[3]], color)

    def cyl(self, pos, scale, color, seg=36):
        x, y, z = pos
        rx, hy, rz = scale[0] / 2, scale[1] / 2, scale[2] / 2
        top, bot = [], []
        for i in range(seg):
            a = i / seg * 2 * math.pi
            top.append((x + math.cos(a) * rx, y + hy, z + math.sin(a) * rz))
            bot.append((x + math.cos(a) * rx, y - hy, z + math.sin(a) * rz))
        for i in range(seg):
            j = (i + 1) % seg
            self.quad(bot[i], bot[j], top[j], top[i], color)
            self.tri((x, y + hy, z), top[j], top[i], color)
            self.tri((x, y - hy, z), bot[i], bot[j], color)

    def disc(self, pos, diameter, height, color, seg=36):
        # disc_ lathe de render.hpp: raio maximo = diameter/2
        self.cyl(pos, (diameter, height, diameter), color, seg=seg)

    def sphere(self, pos, diam, color, seg=24, rings=16):
        r = diam / 2
        pts = []
        for ri in range(rings + 1):
            phi = ri / rings * math.pi
            row = []
            for si in range(seg):
                th = si / seg * 2 * math.pi
                n = (math.sin(phi) * math.cos(th), math.cos(phi),
                     math.sin(phi) * math.sin(th))
                row.append(add(pos, mul(n, r)))
            pts.append(row)
        for ri in range(rings):
            for si in range(seg):
                sj = (si + 1) % seg
                self.quad(pts[ri][si], pts[ri + 1][si], pts[ri + 1][sj],
                          pts[ri][sj], color)

    def ring(self, pos, diam, color, seg=48):
        x, y, z = pos
        for i in range(seg):
            a0, a1 = i / seg * 2 * math.pi, (i + 1) / seg * 2 * math.pi
            def pt(a, r): return (x + math.cos(a) * r, y, z + math.sin(a) * r)
            self.quad(pt(a0, diam * 0.42), pt(a1, diam * 0.42),
                      pt(a1, diam * 0.5), pt(a0, diam * 0.5), color)

    def beam(self, a, b, thickness, color):
        d = sub(b, a)
        length = math.sqrt(dot(d, d))
        if length < 1e-6:
            return
        y = mul(d, 1 / length)
        ref = (1, 0, 0) if abs(y[1]) > 0.9 else (0, 1, 0)
        x = norm(cross(ref, y))
        z = cross(x, y)
        h = thickness / 2
        corners = []
        for end in (a, b):
            for sx, sz in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                corners.append(add(end, add(mul(x, sx * h), mul(z, sz * h))))
        for i in range(4):
            j = (i + 1) % 4
            self.quad(corners[i], corners[j], corners[4 + j], corners[4 + i],
                      color)
        self.quad(corners[0], corners[3], corners[2], corners[1], color)
        self.quad(corners[4], corners[5], corners[6], corners[7], color)

    def text(self, s, center, char_h, color):
        px = char_h / 5.0
        char_w = px * 4.0
        total = char_w * len(s) - px
        x0 = center[0] - total / 2
        y0 = center[1] + char_h / 2
        for i, ch in enumerate(s.upper()):
            glyph = FONT.get(ch)
            if not glyph:
                continue
            for row in range(5):
                for col in range(3):
                    if not (glyph >> (14 - (row * 3 + col))) & 1:
                        continue
                    x = x0 + i * char_w + col * px
                    y = y0 - (row + 1) * px
                    z = center[2]
                    self.quad((x, y, z), (x + px, y, z), (x + px, y + px, z),
                              (x, y + px, z), color, lit=False)

    def text_flat(self, s, center, char_h, color):
        # textFlat de render.hpp (rotY=0): letras deitadas sobre a bola
        px = char_h / 5.0
        char_w = px * 4.0
        total = char_w * len(s) - px
        x0 = center[0] - total / 2
        z0 = center[2] - char_h / 2
        for i, ch in enumerate(s.upper()):
            glyph = FONT.get(ch)
            if not glyph:
                continue
            for row in range(5):
                for col in range(3):
                    if not (glyph >> (14 - (row * 3 + col))) & 1:
                        continue
                    x = x0 + i * char_w + col * px
                    z = z0 + row * px
                    y = center[1]
                    self.quad((x, y, z), (x + px, y, z),
                              (x + px, y, z + px), (x, y, z + px),
                              color, lit=False)


def rack_balls():
    """Formacao inicial de Table::setup (sinuca/pool/treino)."""
    balls = [(0, 0.0, -HALF_L * 0.5)]
    order = [1, 9, 2, 8, 10, 3, 11, 4, 12, 5, 13, 6, 14, 7, 15]
    apex_z = HALF_L * 0.5
    dx, dz = BALL_R * 2.02, BALL_R * 1.76
    idx = 0
    for row in range(5):
        for i in range(row + 1):
            balls.append((order[idx], (i - row * 0.5) * dx,
                          apex_z + row * dz))
            idx += 1
    return balls


def build_scene(mode='sinuca', balls=None, panel2='', message='',
                aim=None, pocket_fx=None, shop=False, coins=0,
                cue_material=1, ray=None, panel=True):
    """Replica drawScene(). aim=(dirx, dirz, power, spin_label|None).
    pocket_fx=(x, z) fisico da cacapa com confete. balls=[(numero,x,z)]."""
    s = Scene()
    if balls is None:
        balls = rack_balls()
    carom = mode == 'carom'
    pool = mode == 'pool'

    def W(x, y, z): return (x, y, z)
    def P(x, z, y): return (x, y, TABLE_Z + z)  # physToWorld

    # Sala (VR completo)
    s.box(W(0, -0.05, -1.2), (8, 0.1, 8), (0.12, 0.11, 0.13))
    s.box(W(0, 1.6, -3.8), (8, 3.2, 0.1), (0.09, 0.10, 0.13))

    # Mesa (drawTable): feltro verde classico; azul no pool
    rail_w = 0.11
    table_w = HALF_W * 2 + rail_w * 2
    table_l = HALF_L * 2 + rail_w * 2
    wood = (0.36, 0.21, 0.11)
    wood_dark = (wood[0] * 0.68, wood[1] * 0.68, wood[2] * 0.68)
    felt = (0.05, 0.32, 0.55) if pool else (0.05, 0.42, 0.22)
    felt_dark = tuple(c * 0.82 for c in felt)
    s.box(W(0, TABLE_Y - 0.09, TABLE_Z), (table_w, 0.14, table_l), wood_dark)
    for sx in (-table_w * 0.42, table_w * 0.42):
        for sz in (-table_l * 0.42, table_l * 0.42):
            s.box(W(sx, (TABLE_Y - 0.16) * 0.5, TABLE_Z + sz),
                  (0.13, TABLE_Y - 0.16, 0.13), wood_dark)
    for i in range(8):  # feltro com faixas
        z0 = -HALF_L + i * (HALF_L * 2 / 8.0)
        s.box(W(0, TABLE_Y - 0.005, TABLE_Z + z0 + HALF_L / 8.0),
              (HALF_W * 2, 0.02, HALF_L * 2 / 8.0 + 0.002),
              felt if i % 2 else felt_dark)
    cushion_y = TABLE_Y + 0.022
    for sx in (-1.0, 1.0):
        s.box(W(sx * (HALF_W + rail_w * 0.5), cushion_y, TABLE_Z),
              (rail_w, 0.055, table_l), wood)
        s.box(W(sx * (HALF_W + 0.018), cushion_y, TABLE_Z),
              (0.036, 0.045, HALF_L * 2), felt_dark)
    for sz in (-1.0, 1.0):
        s.box(W(0, cushion_y, TABLE_Z + sz * (HALF_L + rail_w * 0.5)),
              (table_w, 0.055, rail_w), wood)
        s.box(W(0, cushion_y, TABLE_Z + sz * (HALF_L + 0.018)),
              (HALF_W * 2, 0.045, 0.036), felt_dark)
    for i in range(12):  # veios nas molduras laterais
        z = -table_l * 0.5 + (i + 0.5) * table_l / 12.0
        tone = 0.85 + 0.30 * abs(math.sin(i * 2.3))
        for sx in (-1.0, 1.0):
            s.box(W(sx * (HALF_W + rail_w * 0.5), cushion_y + 0.029,
                    TABLE_Z + z),
                  (rail_w - 0.01, 0.004, table_l / 12.0 - 0.006),
                  tuple(c * tone for c in wood))
    # Bloco de giz azul classico sobre a moldura
    s.box(W(HALF_W + rail_w * 0.5, cushion_y + 0.045, TABLE_Z - 0.55),
          (0.045, 0.030, 0.045), (0.25, 0.45, 0.85))
    s.box(W(HALF_W + rail_w * 0.5, cushion_y + 0.062, TABLE_Z - 0.55),
          (0.036, 0.006, 0.036), (0.15, 0.30, 0.65))
    for i in range(-3, 4):  # diamantes
        if i == 0:
            continue
        for sx in (-1.0, 1.0):
            s.disc(W(sx * (HALF_W + rail_w * 0.5), cushion_y + 0.032,
                     TABLE_Z + i * HALF_L / 4.0),
                   0.018, 0.005, (0.95, 0.93, 0.85), seg=16)
    for i in range(-1, 2):
        for sz in (-1.0, 1.0):
            s.disc(W(i * HALF_W / 2.0, cushion_y + 0.032,
                     TABLE_Z + sz * (HALF_L + rail_w * 0.5)),
                   0.018, 0.005, (0.95, 0.93, 0.85), seg=16)
    # Linha de saida e marcas
    s.box(W(0, TABLE_Y + 0.006, TABLE_Z - HALF_L * 0.5),
          (HALF_W * 2, 0.003, 0.012), (0.92, 0.94, 0.95))
    s.disc(W(0, TABLE_Y + 0.006, TABLE_Z), 0.02, 0.004, (0.92, 0.94, 0.95),
           seg=16)
    s.disc(W(0, TABLE_Y + 0.006, TABLE_Z + HALF_L * 0.5), 0.02, 0.004,
           (0.92, 0.94, 0.95), seg=16)
    # Cacapas (nao na carambola)
    if not carom:
        px = [-HALF_W, HALF_W, -HALF_W, HALF_W, -HALF_W, HALF_W]
        pz = [-HALF_L, -HALF_L, 0, 0, HALF_L, HALF_L]
        pulse = 1.0 + (0.25 if pocket_fx else 0.0)
        for i in range(6):
            s.cyl(W(px[i], TABLE_Y + 0.012, TABLE_Z + pz[i]),
                  (POCKET_R * 2.15 * pulse, 0.03, POCKET_R * 2.15 * pulse),
                  (0.03, 0.03, 0.035))
            s.ring(W(px[i], TABLE_Y + 0.028, TABLE_Z + pz[i]),
                   POCKET_R * 2.3 * pulse, (0.72, 0.55, 0.25))

    # Bolas (drawBalls)
    for number, bx, bz in balls:
        pos = P(bx, bz, TABLE_Y + BALL_R)
        s.disc(P(bx + 0.012, bz + 0.012, TABLE_Y + 0.007),
               BALL_R * 2.15, 0.003, (0.02, 0.10, 0.05), seg=24)
        col = CAROM_COLORS[number] if carom else BALL_COLORS[number]
        if 9 <= number <= 15 and not carom:  # listrada
            s.sphere(pos, BALL_R * 2, (0.96, 0.95, 0.92))
            s.cyl(pos, (BALL_R * 2.02, BALL_R * 1.05, BALL_R * 2.02), col)
        else:
            s.sphere(pos, BALL_R * 2, col)
        if number > 0 and not carom:
            s.disc((pos[0], pos[1] + BALL_R * 0.92, pos[2]),
                   BALL_R * 1.05, 0.004, (0.97, 0.96, 0.93), seg=24)
            s.text_flat(str(number),
                        (pos[0], pos[1] + BALL_R * 0.95, pos[2]),
                        BALL_R * 0.85, (0.08, 0.08, 0.10))
        if number == 0:
            s.disc((pos[0], pos[1] + BALL_R * 0.95, pos[2]),
                   0.008, 0.003, (0.85, 0.15, 0.15), seg=12)

    # Efeito de encacapar: confete classico (spawnPocketFx, t~0.32s)
    if pocket_fx:
        fx, fz = pocket_fx
        rng = random.Random(42)
        cols = [(0.98, 0.80, 0.15), (0.15, 0.75, 0.35),
                (0.20, 0.45, 0.95), (0.92, 0.25, 0.30)]
        t = 0.17
        for i in range(36):
            a = rng.uniform(0, 6.283)
            sp = rng.uniform(0.2, 0.8)
            vx, vz = math.cos(a) * sp, math.sin(a) * sp
            vy = 1.1 + sp
            x = fx + vx * t
            z = fz + vz * t
            y = TABLE_Y + 0.05 + vy * t - 0.5 * 2.2 * t * t
            s.box(P(x, z, max(y, TABLE_Y + 0.02)), (0.011,) * 3,
                  cols[i % 4], rot_y=i * 0.7)
        # Anel de impacto (drawFx)
        s.ring(P(fx, fz, TABLE_Y + 0.012), 0.06 + 0.5 * 0.30,
               (0.98, 0.88 - 0.5 * 0.4, 0.45))

    # Mira (drawAim): linha guia, taco, barra de forca, efeito
    if aim:
        dx, dz, power, spin_label = aim
        ln = math.hypot(dx, dz)
        dx, dz = dx / ln, dz / ln
        cue = next(b for b in balls if b[0] == 0)
        cx, cz = cue[1], cue[2]
        for i in range(1, 15):
            tt = i * 0.09
            x, z = cx + dx * tt, cz + dz * tt
            if abs(x) > HALF_W or abs(z) > HALF_L:
                break
            fade = 1.0 - i / 16.0
            s.disc(P(x, z, TABLE_Y + 0.010), 0.016, 0.004,
                   (0.95 * fade + 0.2, 0.85 * fade + 0.15, 0.30), seg=12)
        pull = 0.05 + power * 0.30
        tip = P(cx - dx * (BALL_R + pull), cz - dz * (BALL_R + pull),
                TABLE_Y + BALL_R + 0.015)
        butt = P(cx - dx * (BALL_R + pull + 1.45),
                 cz - dz * (BALL_R + pull + 1.45),
                 TABLE_Y + BALL_R + 0.16)
        cue_col = CUE_MATERIALS[cue_material][5]
        mid = add(tip, mul(sub(butt, tip), 0.45))
        s.beam(tip, mid, 0.016, (0.88, 0.76, 0.55))
        s.beam(mid, butt, 0.026, cue_col)
        s.sphere(tip, 0.020, (0.25, 0.45, 0.85), seg=12, rings=8)
        base = P(cx, cz, TABLE_Y + 0.16)
        s.box(base, (0.34, 0.028, 0.012), (0.10, 0.11, 0.14))
        if power > 0.01:
            pc = (0.25 + power * 0.75, 0.85 - power * 0.55, 0.25)
            fill = (base[0] - (0.17 - 0.17 * power), base[1], base[2])
            s.box(fill, (0.34 * power, 0.020, 0.014), pc)
        if spin_label:
            s.text(spin_label, (base[0], base[1] + 0.055, base[2]), 0.035,
                   (0.95, 0.85, 0.40))

    # Painel (drawPanel)
    if panel:
        s.box(W(0, 2.02, MENU_Z), (1.75, 0.34, 0.04), (0.07, 0.09, 0.13))
        s.text('BILHAR VR', W(0, 2.13, MENU_Z + 0.03), 0.085,
               (0.98, 0.85, 0.35))
        s.text(panel2, W(0, 2.02, MENU_Z + 0.03), 0.045, (0.92, 0.94, 0.96))
        s.text(message, W(0, 1.93, MENU_Z + 0.03), 0.042, (0.55, 0.90, 0.65))

    # Loja (drawShop, aba TACOS; saldo/posse coerentes com a cena)
    if shop:
        s.text(f'LOJA   SALDO {coins} MOEDAS', W(0, 1.80, MENU_Z + 0.03),
               0.062, (0.98, 0.85, 0.35))
        for c, name in enumerate(['TACOS', 'GIZ', 'FELTROS', 'BOLAS',
                                  'EFEITOS']):
            tx = -0.76 + c * 0.38
            active = c == 0
            s.box(W(tx, 1.66, MENU_Z), (0.36, 0.11, 0.035),
                  (0.16, 0.45, 0.28) if active else (0.10, 0.14, 0.20))
            s.text(name, W(tx, 1.66, MENU_Z + 0.03), 0.042,
                   (1.0, 0.95, 0.70) if active else (0.92, 0.94, 0.96))
        # posse: plastico equipado, madeira+bronze possuidos, prata a venda
        states = ['EQUIPADO', 'POSSUO - CLIQUE P/ EQUIPAR',
                  'POSSUO - CLIQUE P/ EQUIPAR', '900 MOEDAS',
                  '1800 MOEDAS - BLOQUEADO', '3500 MOEDAS - BLOQUEADO',
                  '6500 MOEDAS - BLOQUEADO', '11000 MOEDAS - BLOQUEADO']
        for i, (name, price, pw, pr, ef, col) in enumerate(CUE_MATERIALS):
            y = 1.48 - i * 0.135
            row_col = ((0.16, 0.45, 0.28) if i == 0 else
                       (0.18, 0.26, 0.38) if i == 3 else (0.10, 0.14, 0.20))
            s.box(W(0, y, MENU_Z), (1.90, 0.125, 0.035), row_col)
            s.beam(W(-0.88, y, MENU_Z + 0.04), W(-0.58, y, MENU_Z + 0.04),
                   0.024, col)
            afford = i <= 3
            text_col = (0.94, 0.95, 0.97) if afford else (0.62, 0.66, 0.72)
            s.text(f'{name}   {states[i]}', W(0.16, y + 0.028, MENU_Z + 0.03),
                   0.040, text_col)
            s.text(f'{RARITY[i]}  FOR {pw} PRE {pr} EFE {ef}',
                   W(0.16, y - 0.030, MENU_Z + 0.03), 0.034,
                   (0.72, 0.78, 0.86))
        s.text('MOEDAS SO JOGANDO. SEM DINHEIRO REAL. B VOLTA',
               W(0, 0.30, MENU_Z + 0.03), 0.036, (0.70, 0.76, 0.84))

    # Raio do controle (drawScene)
    if ray:
        origin, end = ray
        s.beam(origin, end, 0.004, (0.95, 0.55, 0.30))
        s.sphere(origin, 0.035, (0.25, 0.27, 0.32), seg=12, rings=8)
    return s


def shade(color, normal, lit):
    if lit:
        diff = max(dot(normal, LIGHT), 0.0)
        f = 0.42 + 0.68 * diff
        color = tuple(c * f for c in color)
    return tuple(int(round(255 * min(max(c, 0.0), 1.0) ** GAMMA))
                 for c in color)


def render(scene, eye, target, w, h, vfov_deg=55, ss=None):
    """Rasteriza com z-buffer (1/z interpolado), supersampling + reducao."""
    if ss is None:
        ss = 2 if max(w, h) <= 1600 else 1
    # screenshots 2560x1440 em 2x como no futebol de botao
    if (w, h) in ((2560, 1440), (3000, 900)):
        ss = 2
    fwd = norm(sub(target, eye))
    right = norm(cross(fwd, (0, 1, 0)))
    up = cross(right, fwd)
    cw, ch = w * ss, h * ss
    focal = (ch / 2) / math.tan(math.radians(vfov_deg) / 2)
    frame = np.empty((ch, cw, 3), dtype=np.uint8)
    frame[:] = shade(CLEAR, (0, 0, 1), False)
    zbuf = np.zeros((ch, cw), dtype=np.float32)
    for verts, color, lit in scene.tris:
        cam = []
        ok = True
        for v in verts:
            d = sub(v, eye)
            cz = dot(d, fwd)
            if cz < 0.05:
                ok = False
                break
            cam.append((dot(d, right), dot(d, up), cz))
        if not ok:
            continue
        xs = [cw / 2 + cx / cz * focal for cx, cy, cz in cam]
        ys = [ch / 2 - cy / cz * focal for cx, cy, cz in cam]
        iz = [1.0 / cz for cx, cy, cz in cam]
        x0 = max(int(math.floor(min(xs))), 0)
        x1 = min(int(math.ceil(max(xs))), cw - 1)
        y0 = max(int(math.floor(min(ys))), 0)
        y1 = min(int(math.ceil(max(ys))), ch - 1)
        if x1 < x0 or y1 < y0:
            continue
        area = ((xs[1] - xs[0]) * (ys[2] - ys[0]) -
                (ys[1] - ys[0]) * (xs[2] - xs[0]))
        if abs(area) < 1e-9:
            continue
        n = norm(cross(sub(verts[1], verts[0]), sub(verts[2], verts[0])))
        if dot(n, sub(eye, verts[0])) < 0:
            n = mul(n, -1)
        fill = shade(color, n, lit)
        gx = np.arange(x0, x1 + 1, dtype=np.float32) + 0.5
        for row0 in range(y0, y1 + 1, 256):
            row1 = min(row0 + 255, y1)
            gy = np.arange(row0, row1 + 1, dtype=np.float32) + 0.5
            px, py = np.meshgrid(gx, gy)
            w0 = ((xs[1] - px) * (ys[2] - py) -
                  (ys[1] - py) * (xs[2] - px)) / area
            w1 = ((xs[2] - px) * (ys[0] - py) -
                  (ys[2] - py) * (xs[0] - px)) / area
            w2 = 1.0 - w0 - w1
            inside = (w0 >= 0) & (w1 >= 0) & (w2 >= 0)
            if not inside.any():
                continue
            depth = w0 * iz[0] + w1 * iz[1] + w2 * iz[2]
            sub_z = zbuf[row0:row1 + 1, x0:x1 + 1]
            hit = inside & (depth > sub_z)
            if not hit.any():
                continue
            sub_z[hit] = depth[hit]
            frame[row0:row1 + 1, x0:x1 + 1][hit] = fill
    img = Image.fromarray(frame)
    if ss != 1:
        img = img.resize((w, h), Image.LANCZOS)
    assert img.size == (w, h), img.size
    return img


def scattered():
    """Partida de sinuca em andamento (bolas espalhadas, algumas ja fora)."""
    return [
        (0, -0.30, 0.72), (8, 0.18, -0.10), (3, 0.42, -0.55),
        (11, -0.48, -0.30), (5, 0.05, 0.30), (14, -0.15, -0.85),
        (1, 0.55, 0.55), (9, -0.58, -0.62), (6, 0.30, 1.05),
        (12, -0.05, -1.15), (7, 0.50, -1.05), (10, -0.42, 0.15),
    ]


def screenshots():
    shots = []

    # a) Vista geral da mesa de sinuca, formacao inicial
    scene = build_scene(
        panel2='SINUCA BRASILEIRA   VOCE 0 X 0 IA   MOEDAS 340',
        message='SUA VEZ. MIRE E TAQUE!')
    shots.append(('screenshot-1.png', scene,
                  (1.90, 2.05, 0.85), (-0.05, 0.78, -1.40), 52))

    # b) Mira com taco, linha guia, barra de forca e efeito
    scene = build_scene(
        balls=scattered(),
        panel2='SINUCA BRASILEIRA   VOCE 23 X 11 IA   MOEDAS 340',
        message='PUXE O TACO E SOLTE O GATILHO',
        aim=(0.48, -0.82, 0.62, 'EFEITO DIR'), cue_material=1)
    shots.append(('screenshot-2.png', scene,
                  (1.50, 1.90, 1.00), (-0.15, 0.85, -0.95), 55))

    # c) Encacapar com confete na cacapa do canto
    balls = [(0, 0.28, 0.55), (8, -0.20, -0.25), (3, -0.45, 0.40),
             (11, 0.10, -0.80), (5, -0.55, -0.95), (14, 0.45, -0.35),
             (1, -0.08, 1.00), (9, 0.52, 0.95), (6, -0.35, -0.55)]
    scene = build_scene(
        balls=balls,
        panel2='SINUCA BRASILEIRA   VOCE 31 X 11 IA   MOEDAS 350',
        message='ENCACAPOU! +8 PONTOS',
        pocket_fx=(-HALF_W, HALF_L))
    shots.append(('screenshot-3.png', scene,
                  (-1.50, 1.90, 1.00), (0.22, 0.88, -0.98), 57))

    # d) Carambola 3 tabelas: sem cacapas, 3 bolas, mira na tabela
    balls = [(0, -0.35, -0.71), (1, 0.35, -0.71), (2, 0.0, 0.71)]
    scene = build_scene(
        mode='carom', balls=balls,
        panel2='CARAMBOLA 3 TABELAS   VOCE 2 X 1 IA   MOEDAS 340',
        message='SUA VEZ. MIRE E TAQUE!',
        aim=(0.85, 0.55, 0.45, None), cue_material=1)
    shots.append(('screenshot-4.png', scene,
                  (-2.15, 2.30, 0.80), (0.05, 0.85, -1.30), 54))

    # e) Loja: abas, tacos por material, precos em moedas
    scene = build_scene(
        balls=rack_balls(), shop=True, coins=1250,
        panel2='MOEDAS 1250   TACO PLASTICO',
        message='LOJA: TACOS')
    shots.append(('screenshot-5.png', scene,
                  (0.35, 2.25, 1.15), (-0.02, 1.02, MENU_Z), 60))

    for name, scene, eye, target, fov in shots:
        img = render(scene, eye, target, 2560, 1440, fov)
        path = os.path.join(OUT, name)
        img.save(path)
        print(name, img.size, os.path.getsize(path), 'bytes')


def fit_font(draw, text, max_w, start):
    size = start
    while size > 10:
        font = ImageFont.truetype(FONT_TTF, size)
        if draw.textlength(text, font=font) <= max_w:
            return font
        size -= 4
    return ImageFont.truetype(FONT_TTF, 10)


def add_title(img, y_frac=0.055, max_w_frac=0.80, start=None):
    """Titulo exato centralizado com sombra, dentro da area segura."""
    w, h = img.size
    overlay = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    band_h = int(h * 0.30) if h > 700 else int(h * 0.52)
    for i in range(band_h):
        alpha = int(165 * (1 - i / band_h))
        d.line([(0, i), (w, i)], fill=(4, 10, 18, alpha))
    img = Image.alpha_composite(img.convert('RGBA'), overlay)
    d = ImageDraw.Draw(img)
    font = fit_font(d, TITLE, w * max_w_frac, start or int(h * 0.13))
    tw = d.textlength(TITLE, font=font)
    x = (w - tw) / 2
    y = h * y_frac
    d.text((x + 4, y + 5), TITLE, font=font, fill=(0, 0, 0, 200))
    d.text((x, y), TITLE, font=font, fill=(255, 255, 255, 255))
    return img.convert('RGB')


def cover_scene():
    return build_scene(
        balls=scattered(), panel=False,
        aim=(0.48, -0.82, 0.55, None), cue_material=4)


def covers():
    scene = cover_scene()
    jobs = [
        ('cover-landscape.png', 2560, 1440, (1.55, 2.10, 0.95),
         (-0.05, 0.70, -1.25), 50),
        ('cover-square.png', 1440, 1440, (1.15, 2.35, 1.15),
         (-0.05, 0.62, -1.25), 54),
        ('cover-portrait.png', 1008, 1440, (0.85, 2.45, 1.20),
         (-0.05, 0.60, -1.25), 56),
        ('hero-cover.png', 3000, 900, (1.30, 1.80, 0.70),
         (-0.10, 0.72, -1.15), 48),
        ('universal-basic.png', 2560, 1440, (1.55, 2.10, 0.95),
         (-0.05, 0.70, -1.25), 50),
    ]
    for name, w, h, eye, target, fov in jobs:
        img = render(scene, eye, target, w, h, fov)
        img = add_title(img)
        path = os.path.join(OUT, name)
        img.save(path)
        print(name, img.size, os.path.getsize(path), 'bytes')


def make_icon(size=512):
    """Icone: mesa vista de cima, bola 8 grande, branca e taco diagonal.
    Fundo solido (feltro), cantos quadrados, sem texto alem do numero 8."""
    s = size * 4
    img = Image.new('RGB', (s, s), (13, 107, 56))  # feltro verde
    d = ImageDraw.Draw(img)
    # faixas do feltro
    for i in range(6):
        if i % 2:
            d.rectangle([i * s / 6, 0, (i + 1) * s / 6, s],
                        fill=(11, 94, 49))
    # moldura de madeira
    fw = int(s * 0.055)
    d.rectangle([0, 0, s - 1, fw], fill=(92, 54, 28))
    d.rectangle([0, s - fw, s - 1, s - 1], fill=(92, 54, 28))
    d.rectangle([0, 0, fw, s - 1], fill=(92, 54, 28))
    d.rectangle([s - fw, 0, s - 1, s - 1], fill=(92, 54, 28))
    d.rectangle([fw, fw, s - fw, fw + int(s * 0.012)], fill=(61, 36, 18))
    # cacapas nos cantos e meios laterais
    pr = s * 0.052
    for cx, cy in [(fw, fw), (s - fw, fw), (fw, s - fw), (s - fw, s - fw),
                   (fw, s / 2), (s - fw, s / 2)]:
        d.ellipse([cx - pr, cy - pr, cx + pr, cy + pr], fill=(8, 8, 10))
        d.ellipse([cx - pr, cy - pr, cx + pr, cy + pr],
                  outline=(184, 140, 64), width=int(s * 0.008))
    # taco diagonal (atras das bolas), ponta clara + cabo de madeira
    tip = (s * 0.30, s * 0.70)
    mid = (s * 0.13, s * 0.87)
    butt = (s * 0.02, s * 0.98)
    d.line([mid, butt], fill=(120, 78, 40), width=int(s * 0.045))
    d.line([tip, mid], fill=(225, 194, 140), width=int(s * 0.030))
    d.ellipse([tip[0] - s * 0.016, tip[1] - s * 0.016,
               tip[0] + s * 0.016, tip[1] + s * 0.016], fill=(64, 115, 217))
    # bola branca
    bx, by, br = s * 0.375, s * 0.625, s * 0.105
    d.ellipse([bx - br, by - br + s * 0.018, bx + br, by + br + s * 0.018],
              fill=(6, 60, 32))
    d.ellipse([bx - br, by - br, bx + br, by + br], fill=(245, 243, 235))
    d.ellipse([bx - br * 0.55, by - br * 0.72, bx - br * 0.05,
               by - br * 0.22], fill=(255, 255, 255))
    # bola 8 grande
    cx, cy, r = s * 0.63, s * 0.42, s * 0.265
    d.ellipse([cx - r, cy - r + s * 0.022, cx + r, cy + r + s * 0.022],
              fill=(6, 60, 32))
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(20, 20, 23))
    wr = r * 0.46
    d.ellipse([cx - wr, cy - wr, cx + wr, cy + wr], fill=(248, 246, 238))
    font = ImageFont.truetype(FONT_TTF, int(wr * 1.55))
    tw = d.textlength('8', font=font)
    bbox = d.textbbox((0, 0), '8', font=font)
    d.text((cx - tw / 2, cy - (bbox[3] - bbox[1]) / 2 - bbox[1]), '8',
           font=font, fill=(20, 20, 23))
    # brilho
    d.ellipse([cx - r * 0.62, cy - r * 0.78, cx - r * 0.18, cy - r * 0.34],
              fill=(90, 95, 105))
    return img.resize((size, size), Image.LANCZOS)


def main():
    os.makedirs(OUT, exist_ok=True)
    screenshots()
    covers()
    icon = make_icon()
    path = os.path.join(OUT, 'icon-512.png')
    icon.save(path)
    print('icon-512.png', icon.size, os.path.getsize(path), 'bytes')


if __name__ == '__main__':
    main()
