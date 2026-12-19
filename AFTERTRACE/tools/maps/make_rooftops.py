"""Builds the "Neon Rooftops" map from Quaternius' Cyberpunk Game Kit (CC0).

Usage: python -I tools/maps/make_rooftops.py <Cyberpunk Game Kit folder (has Platforms/, Textures/)> <repo root>

Writes assets/models/rooftops/ (pieces + texture + kit.txt) and assets/maps/neon_rooftops.map.
The kit is made for a small character, so every piece is scaled by 1.25.
Nine rooftops over a drop: a sunken centre roof (-1 m), four side roofs (0 m) and four corner roofs (+1 m),
joined by double-width bridges. Falling off kills (the kill plane is 30 m down).
Re-run after changing the layout.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kitlib import Layout  # noqa: E402

SRC, ROOT = sys.argv[1], sys.argv[2]
S = 1.25
L = Layout([os.path.join(SRC, d) for d in ("Platforms", "Pickups and Objects")], scale=S)

P = 4.85          # roof tile pitch (a scaled Platform_4x4 top is 4.84 m)
HALF = P / 2
TOP = 0.05        # a tile's walkable top above its origin
BRIDGE_TOP = 0.125  # a bridge slab's top above its origin

ROOFS = []  # (name, tiles, height)


def roof(name, tiles, y):
    ROOFS.append((name, tiles, y))
    for n, (i, j) in enumerate(tiles):
        L.put("Platform_4x4", i * P, y, j * P, ((i * 3 + j * 5 + n) % 4) * 90)
    xs = [i for i, _ in tiles]
    zs = [j for _, j in tiles]
    L.solid_minmax(min(xs) * P - HALF, y - 1.0, min(zs) * P - HALF, max(xs) * P + HALF, y + TOP,
                   max(zs) * P + HALF)


def bridge(x, z, along_x, y_from, y_to):
    """Double bridge (2.44 m wide, one tile long) centred at x, z; its top is halfway between the roofs."""
    top = (y_from + y_to) / 2 + TOP
    for o in (-0.61, 0.61):
        if along_x:
            L.put("Platform_4x1_Empty", x, top - BRIDGE_TOP, z + o, 0)
        else:
            L.put("Platform_4x1_Empty", x + o, top - BRIDGE_TOP, z, 90)
    hx, hz = (HALF + 0.1, 1.22) if along_x else (1.22, HALF + 0.1)
    L.solid_minmax(x - hx, top - 0.3, z - hz, x + hx, top, z + hz)


# ---------------------------------------------------------------- roofs
YC, YS, YK = -1.0, 0.0, 1.0   # centre, sides, corners
roof("centre", [(i, j) for i in (-1, 0, 1) for j in (-1, 0, 1)], YC)
for sx, sz in ((0, 1), (1, 0), (0, -1), (-1, 0)):
    tiles = [(n, 3 * sz) for n in (-1, 0, 1)] if sz else [(3 * sx, n) for n in (-1, 0, 1)]
    roof(f"side{sx}{sz}", tiles, YS)
for sx in (-1, 1):
    for sz in (-1, 1):
        roof(f"corner{sx}{sz}", [(sx * a, sz * b) for a in (3, 4) for b in (3, 4)], YK)

# ---------------------------------------------------------------- bridges
for s in (-1, 1):
    for o in (-1, 1):
        bridge(o * P, s * 2 * P, False, YC, YS)        # centre <-> north/south roofs
        bridge(s * 2 * P, o * P, True, YC, YS)         # centre <-> east/west roofs
        bridge(o * 2 * P, s * 3 * P, True, YS, YK)     # north/south roofs <-> corners
        bridge(s * 3 * P, o * 2 * P, False, YS, YK)    # east/west roofs <-> corners

# ---------------------------------------------------------------- cover and props
yc, ys, yk = YC + TOP, YS + TOP, YK + TOP
# Centre: two big consoles, stacked air-con units, tanks and boxes.
L.put_on("Computer_Large", -3.6, yc, 0, 90)
L.put_on("Computer_Large", 3.6, yc, 0, 270)
L.put_on("AC_Stacked", 0, yc, -4.2, 0)
L.put_on("AC_Stacked", 0, yc, 4.2, 180)
L.put_on("Tank", -5.6, yc, 5.2, 30)
L.put_on("Tank", 5.6, yc, -5.2, 210)
L.put_on("Lootbox", 5.6, yc, 5.6, 20)
L.put_on("Lootbox", -5.6, yc, -5.6, 200)
for sx in (-1, 1):
    for sz in (-1, 1):
        L.put_on("Light_Square", sx * 6.6, yc, sz * 6.6, 0)

# Side roofs: an air-con unit, a terminal and a stack of units as cover, a street lamp on the outer edge.
for k, (ax, az) in enumerate(((0, 1), (1, 0), (0, -1), (-1, 0))):
    cx, cz = ax * 3 * P, az * 3 * P          # roof centre
    tx, tz = (1, 0) if az else (0, 1)        # along the roof
    yaw = {(0, 1): 180, (1, 0): 270, (0, -1): 0, (-1, 0): 90}[(ax, az)]  # facing the centre
    L.put_on("AC", cx - tx * 4.0, ys, cz - tz * 4.0, yaw)
    L.put_on("Computer", cx + tx * 3.2, ys, cz + tz * 3.2, yaw)
    L.put_on("Light_Street_2", cx + tx * 5.6 + ax * 1.9, ys, cz + tz * 5.6 + az * 1.9, yaw)
    L.put_on("AC_Stacked", cx + tx * 1.2 - ax * 1.4, ys, cz + tz * 1.2 - az * 1.4, yaw)
    L.put_on("Lootbox", cx - tx * 6.0 - ax * 1.4, ys, cz - tz * 6.0 - az * 1.4, yaw)
    # glowing signs hung on the outer face, under the roof edge
    for o in (-3.0, 3.0):
        L.put("Sign_1" if k % 2 else "Sign_3", cx + tx * o + ax * (HALF + 0.08), ys - 0.9,
              cz + tz * o + az * (HALF + 0.08), yaw + 180)

# Corner roofs: a tall screen, an antenna, boxes; the street light sits on the outer corner.
for sx in (-1, 1):
    for sz in (-1, 1):
        cx, cz = sx * 3.5 * P, sz * 3.5 * P
        L.put_on("TV_3", cx + sx * 2.6, yk, cz - sz * 2.4, 0 if sz < 0 else 180)
        L.put_on("Antenna_1", cx + sx * 3.8, yk, cz + sz * 3.8, 0)
        L.put_on("AC_Side", cx - sx * 2.2, yk, cz + sz * 2.6, 90 if sx < 0 else 270)
        L.put_on("Lootbox", cx - sx * 2.6, yk, cz - sz * 2.2, 45)
        L.put_on("Tank", cx + sx * 1.0, yk, cz + sz * 3.4, 0)
        L.put_on("Light_Street_1", cx + sx * 4.4, yk, cz - sz * 0.5, 90 if sx < 0 else 270)
        L.put("Sign_Corner_3_Fenced", cx + sx * (2 * P / 2 + 0.05), yk - 0.9, cz + sz * (2 * P / 2 + 0.05),
              {(1, 1): 0, (1, -1): 90, (-1, -1): 180, (-1, 1): 270}[(sx, sz)])

# ---------------------------------------------------------------- spawns
for ax, az in ((0, 1), (1, 0), (0, -1), (-1, 0)):
    L.spawn(ax * 3 * P - az * 1.6 + ax * 1.2, ys, az * 3 * P + ax * 1.6 + az * 1.2)
for sx in (-1, 1):
    for sz in (-1, 1):
        L.spawn(sx * 3.3 * P, yk, sz * 3.3 * P)

# ---------------------------------------------------------------- Snare Grenade pick-ups
L.pickup(0, YC + TOP, 0)  # middle of the sunken centre
mid = (YC + YS) / 2 + TOP
for x, z in ((P, 2 * P), (2 * P, -P), (-P, -2 * P), (-2 * P, P)):  # on one bridge of each side: exposed
    L.pickup(x, mid, z)

# ---------------------------------------------------------------- kit
DECOR = {"Platform_4x4", "Platform_4x1_Empty", "Sign_1", "Sign_3", "Sign_Corner_3_Fenced", "Antenna_1",
         "Light_Street_1", "Light_Street_2"}
SPECIAL = {
    # street lamps: the pole only
    "Light_Street_1": [(-.12, 0, -.12, .12, 3.6, .12)],
    "Light_Street_2": [(-.15, 0, -.15, .15, 3.3, .15)],
}
DECOR -= set(SPECIAL)
MATERIALS = [
    ("Light", (1.0, 0.92, 0.75), 3.0),
    ("Screen", (0.25, 0.85, 1.0), 2.0),
    ("Texture_Signs", (1.0, 1.0, 1.0), 0.9),
]
L.build(ROOT, "rooftops", "neon_rooftops.map", "Neon Rooftops",
        ["make_rooftops.py", "From Quaternius' Cyberpunk Game Kit (CC0, scaled 1.25). Nine rooftops over a drop:",
         "sunken centre, four side roofs, four raised corner roofs, joined by bridges. Falling off kills."],
        special=SPECIAL, decor=DECOR, materials=MATERIALS,
        extra_textures={"Texture_Signs": "Texture_Sign.png"}, tex_dirs=[os.path.join(SRC, "Textures")],
        license_file=os.path.join(SRC, "License.txt"))
