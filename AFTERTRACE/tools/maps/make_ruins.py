"""Builds the ruins piece kit and the Ruins Courtyard map from Quaternius' Ultimate Modular Ruins (CC0).

  python -I tools/maps/make_ruins.py <ruins OBJ folder> <repo root>

1. Copies the OBJ/MTL pieces the map uses into assets/models/ruins/.
2. Writes assets/models/ruins/kit.txt: one entry per piece with its collision boxes. Boxes are in the
   game's piece space (x mirrored, like the model loaders do). Most pieces use their bounds; pieces with
   openings (windows, arches) or steps get hand-made boxes so movement and echo line of sight match.
3. Writes assets/maps/ruins_courtyard.map.

Re-run after changing the layout below; the .map and kit.txt are the files the game reads.
"""
import os
import shutil
import sys

SRC, ROOT = sys.argv[1], sys.argv[2]
KIT_DIR = os.path.join(ROOT, "assets", "models", "ruins")
MAP_PATH = os.path.join(ROOT, "assets", "maps", "ruins_courtyard.map")

# ---------------------------------------------------------------- piece kit
DECOR = {"Bricks", "Skull", "Grass", "Torch", "Candles_1", "Candles_2", "Flag_Wall", "Pot2_Broken", "Pot3_Broken",
         "Floor_SquareLarge", "Floor_Squares", "Floor_Diamond", "Floor_Standard"}
SPECIAL = {
    # Wall with a window (opening x -0.31..0.29, y 0.4..1.6): echoes are visible through it.
    "Window_Open": [(-1, 0, -.27, -.31, 2, .04), (.29, 0, -.27, 1, 2, .04), (-.31, 0, -.27, .29, .4, .04),
                    (-.31, 1.6, -.27, .29, 2, .04)],
    # Wall with a ragged hole (peek hole, too low to walk through).
    "Wall_Hole": [(-1, 0, -.25, -.45, 2.04, .03), (.4, 0, -.25, 1, 2.04, .03), (-.45, 0, -.25, .4, .4, .03),
                  (-.45, 1.65, -.25, .4, 2.04, .03)],
    # Broken wall: solid to waist height, the ragged top is see-through.
    "Wall_Broken": [(-1, 0, -.26, 1, 1.1, .02)],
    # 4 m wall with a walk-through arch (opening 3 m wide, 3.1 m high).
    "Wall_ArchRound": [(-2, 0, -.25, -1.5, 4, .06), (1.5, 0, -.25, 2, 4, .06), (-1.5, 3.1, -.25, 1.5, 4, .06)],
    "Wall_ArchRound_Overgrown": [(-2, 0, -.26, -1.5, 4, .06), (1.5, 0, -.26, 2, 4, .06),
                                 (-1.5, 3.1, -.26, 1.5, 4, .06)],
    # Free-standing arch: two pillars and the top.
    "Arch_Round": [(-1.55, 0, -.36, -1.15, 3.5, .13), (1.15, 0, -.36, 1.55, 3.5, .13),
                   (-1.15, 2.7, -.36, 1.15, 3.5, .13)],
    # Stairs: 2 x 2 m, rising 0.9 m towards -x, as four 0.225 m steps (movement steps up to 0.55 m).
    "Stairs": [(.5, 0, -1, 1, .225, 1), (0, 0, -1, .5, .45, 1), (-.5, 0, -1, 0, .675, 1), (-1, 0, -1, -.5, .9, 1)],
    # Trees: trunk only.
    "DeadTree_1": [(-.2, 0, -.2, .2, 2.4, .2)],
    "DeadTree_3": [(-.25, 0, -.25, .25, 2.6, .25)],
}
MATERIALS = [
    # name, colour (linear), emissive
    ("Leaf_Texture", (0.06, 0.12, 0.04), 0),
    ("Fire", (1.0, 0.42, 0.08), 3.0),
    ("Light", (1.0, 0.55, 0.2), 2.0),
]


def obj_bounds(path):
    lo = [1e9] * 3
    hi = [-1e9] * 3
    with open(path) as f:
        for line in f:
            if line.startswith("v "):
                v = [float(x) for x in line.split()[1:4]]
                v[0] = -v[0]  # mirror x like the game's loader
                for i in range(3):
                    lo[i] = min(lo[i], v[i])
                    hi[i] = max(hi[i], v[i])
    return lo, hi


# ---------------------------------------------------------------- layout
pieces = []   # (name, x, y, z, yaw)
solids = []   # (cx, cy, cz, sx, sy, sz)
spawns = []   # (x, y, z, yaw)


def put(name, x, y, z, yaw=0):
    pieces.append((name, x, y, z, yaw % 360))


HALF = 18  # playable area -18..18

# Floor: 2 x 2 m tiles, a few patterned ones, none under the raised centre.
for i in range(-17, 18, 2):
    for j in range(-17, 18, 2):
        if abs(i) < 4 and abs(j) < 4:
            continue
        h = (i * 7 + j * 13) % 17
        name = "Floor_Squares" if h == 0 else "Floor_Diamond" if h == 5 else "Floor_SquareLarge"
        put(name, i, 0, j, ((i + j) // 2 % 4) * 90)
solids.append((0, -0.5, 0, 2 * HALF + 4, 1, 2 * HALF + 4))

# Outer wall: two rows of 2 m walls (4 m), columns every 6 m, invisible blockers up to 12 m.
for k, c in enumerate(range(-17, 18, 2)):
    low = "Wall_Overgrown" if k % 4 == 1 else "Wall"
    high = "Window_Open" if k % 6 == 3 else ("Wall_Overgrown" if k % 5 == 2 else "Wall")
    for name, y in ((low, 0), (high, 2)):
        put(name, c, y, HALF + .2, 0)
        put(name, c, y, -HALF - .2, 180)
        put(name, HALF + .2, y, c, 90)
        put(name, -HALF - .2, y, c, 270)
for c in (-18, -12, -6, 0, 6, 12, 18):
    for a, b in ((c, HALF), (c, -HALF), (HALF, c), (-HALF, c)):
        if (a, b) not in [(p[1], p[3]) for p in pieces if p[0] == "Column_Square"]:
            put("Column_Square", a, 0, b)
for s in (1, -1):
    solids.append((0, 6, s * (HALF + .5), 2 * HALF + 2, 12, 1))
    solids.append((s * (HALF + .5), 6, 0, 1, 12, 2 * HALF + 2))
# Torches on the outer columns (decoration, they glow).
for c in (-12, 12):
    put("Torch", c, 1.6, HALF - .4, 0)
    put("Torch", c, 1.6, -HALF + .4, 180)
    put("Torch", HALF - .4, 1.6, c, 90)
    put("Torch", -HALF + .4, 1.6, c, 270)

# Raised centre: 8 x 8 m, 0.9 m high, stairs north and south, a statue on top.
TOP = 0.9
for a in (-3, -1, 1, 3):
    for b in (-3, -1, 1, 3):
        put("Floor_Standard", a, TOP - .03, b, 0)
for x in (-3, 3):
    put("Wall", x, TOP - 2, 4, 0)
    put("Wall", x, TOP - 2, -4, 180)
for x in (-1.5, 1.5):
    put("Wall_Half", x, TOP - 2, 4, 180)
    put("Wall_Half", x, TOP - 2, -4, 0)
for z in (-3, -1, 1, 3):
    put("Wall", 4, TOP - 2, z, 90)
    put("Wall", -4, TOP - 2, z, 270)
put("Stairs", 0, 0, 5, 270)
put("Stairs", 0, 0, -5, 90)
solids.append((0, TOP / 2, 0, 8, TOP, 8))
put("Statue_Stag", -0.5, TOP, 0, 0)
put("Wall_Broken", 3.2, TOP, 0, 90)
put("Wall_Broken", -3.2, TOP, 0, 270)
put("Candles_1", 2.6, TOP, 2.6, 0)
put("Candles_2", -2.6, TOP, -2.6, 180)

# Arched walls between the outer wall and the middle of each side: break the long sightlines along the edge.
put("Wall_ArchRound", 0, 0, 16, 90)
put("Wall_ArchRound_Overgrown", 0, 0, -16, 90)
put("Wall_ArchRound_Overgrown", 16, 0, 0, 0)
put("Wall_ArchRound", -16, 0, 0, 0)
for a, b in ((0, 13.9), (0, -13.9), (13.9, 0), (-13.9, 0)):
    put("Column_Square", a, 0, b)

# Waist-high cover in the lanes between the centre and the arches.
put("Wall_Broken", 0, 0, 10.5, 0)
put("Wall_Broken", 0, 0, -10.5, 180)
put("Wall_Broken", 10.5, 0, 0, 90)
put("Wall_Broken", -10.5, 0, 0, 270)
put("Crate", 1.6, 0, 11.2, 0)
put("Barrel", -1.4, 0, -11.3, 0)
put("Pot1", 11.3, 0, -1.5, 0)
put("Crate", -11.2, 0, 1.6, 0)

# Four L-shaped ruined buildings, one per quadrant, each open towards its corner.
for sx, sz in ((1, 1), (-1, 1), (1, -1), (-1, -1)):
    ya = 0 if sz > 0 else 180
    yb = 90 if sx > 0 else 270
    for k, name in enumerate(("Wall", "Window_Open", "Wall_Broken")):
        put(name, sx * (8 + 2 * k), 0, sz * 8, ya)
    put("Wall_Hole", sx * 8, 0, sz * 10, yb)
    put("Wall", sx * 8, 0, sz * 12, yb)
    put("Wall", sx * 8, 2, sz * 10, yb)
    put("Wall_Broken", sx * 8, 2, sz * 12, yb)
    for a, b in ((8, 8), (13.2, 8), (8, 13.2)):
        put("Column_Square", sx * a, 0, sz * b)
    put("Bricks", sx * 9.5, 0, sz * 6.8, 0)

# Props inside the buildings (different in each corner).
put("Crate", 11.0, 0, 11.0, 0)
put("Crate", 11.85, 0, 11.0, 0)
put("Crate", 11.4, 0.82, 11.0, 0)
put("Barrel", 10.0, 0, 12.6, 0)
put("Cart", -11.0, 0, 11.2, 90)
put("Chest", -9.4, 0, 13.0, 0)
put("Bookcase_Full", 11.0, 0, -8.6, 0)
put("Pot1", 9.2, 0, -12.0, 0)
put("Pot3", 9.8, 0, -12.5, 0)
put("Pot2_Broken", 10.4, 0, -11.8, 0)
put("DeadTree_3", -11.5, 0, -11.5, 0)
put("Skull", -10.2, 0, -12.6, 40)
put("Bricks", -12.6, 0, -10.0, 90)

# Small details along the walls.
for x, z, r in ((-5, 17.3, 0), (6.5, -17.3, 20), (17.3, 6.5, 0), (-17.3, -5.5, 0), (4.5, 6.5, 0), (-5.5, -6.2, 0),
                (6.2, -5.4, 0), (-6.4, 5.2, 0)):
    put("Grass", x, 0, z, r)
put("Flag_Wall", 6, 2.2, HALF - .1, 0)
put("Flag_Wall", -6, 2.2, -HALF + .1, 180)

# Spawns: corners of the buildings' yards and beside the arches, facing the centre.
spawns += [(15.5, 0, 15.5, 225), (-15.5, 0, 15.5, 135), (15.5, 0, -15.5, 315), (-15.5, 0, -15.5, 45),
           (3, 0, 15.5, 180), (-3, 0, -15.5, 0), (15.5, 0, -3, 270), (-15.5, 0, 3, 90)]

# ---------------------------------------------------------------- write
used = sorted({p[0] for p in pieces})
os.makedirs(KIT_DIR, exist_ok=True)
kit = ["# Ultimate Modular Ruins piece kit (generated by tools/maps/make_ruins.py).",
       "#   piece <name> <file.obj>",
       "#   solid minx miny minz maxx maxy maxz   collision box, piece space (x mirrored like the model)",
       "#   material <name> r g b [emissive]      colour override (linear)", ""]
for name, col, em in MATERIALS:
    kit.append(f"material {name} {col[0]:g} {col[1]:g} {col[2]:g} {em:g}")
kit.append("")
for name in used:
    for ext in (".obj", ".mtl"):
        shutil.copyfile(os.path.join(SRC, name + ext), os.path.join(KIT_DIR, name + ext))
    kit.append(f"piece {name} {name}.obj")
    if name in DECOR:
        continue
    boxes = SPECIAL.get(name)
    if boxes is None:
        lo, hi = obj_bounds(os.path.join(SRC, name + ".obj"))
        lo[1] = max(lo[1], 0.0)
        boxes = [tuple(round(v, 3) for v in lo + hi)]
    for b in boxes:
        kit.append("solid " + " ".join(f"{v:g}" for v in b))
with open(os.path.join(KIT_DIR, "kit.txt"), "w", newline="\n") as f:
    f.write("\n".join(kit) + "\n")

out = ["# AFTERTRACE: Ruins Courtyard (generated by tools/maps/make_ruins.py from Quaternius' Ultimate Modular",
       "# Ruins, CC0). 36 x 36 m: a raised centre with a statue, four L-shaped ruins, arches on each side.",
       "name Ruins Courtyard", "kit ruins", ""]
for s in solids:
    out.append("solid " + " ".join(f"{v:g}" for v in s))
out.append("")
for name, x, y, z, yaw in pieces:
    out.append(f"piece {name} {x:g} {y:g} {z:g} {yaw:g}")
out.append("")
for x, y, z, yaw in spawns:
    out.append(f"spawn {x:g} {y:g} {z:g} {yaw:g}")
# Snare Grenade pick-ups: two on the raised centre, one in each lane between the ruins.
out.append("")
for x, y, z in [(2.6, 0.9, 2.6), (-2.6, 0.9, -2.6), (13, 0, 0), (-13, 0, 0), (0, 0, 13), (0, 0, -13)]:
    out.append(f"pickup {x:g} {y:g} {z:g}")
with open(MAP_PATH, "w", newline="\n") as f:
    f.write("\n".join(out) + "\n")
print(f"{len(used)} piece types, {len(pieces)} placements, {len(solids)} extra solids, {len(spawns)} spawns")
