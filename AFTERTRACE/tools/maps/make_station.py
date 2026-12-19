"""Builds the "Station Core" map from Quaternius' Modular SciFi MegaKit (CC0).

Usage: python -I tools/maps/make_station.py <MegaKit folder (has OBJ/ and Textures/)> <repo root>

Writes assets/models/station/ (pieces + textures + kit.txt) and assets/maps/station_core.map.
44 x 44 m hall on a 4 m grid: a 2 m raised deck in the middle (stairs north/south, ramps east/west),
four L-shaped bunkers in the corners, crates and pillars along the lanes, windowed outer walls.
Re-run after changing the layout.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kitlib import Layout  # noqa: E402

SRC, ROOT = sys.argv[1], sys.argv[2]
OBJ = os.path.join(SRC, "OBJ")
L = Layout([os.path.join(OBJ, d) for d in ("Walls", "Platforms", "Columns", "Props", "Decals")])

T = 4.0                # tile size
K = 5                  # tiles from the centre to the outer ring (centres at -20..20)
EDGE = K * T + T / 2   # 22: the outer wall line
DECK = 2.0             # deck height

# Wall pieces stand on the +x edge of their tile (game space) and face the tile's centre; yaw turns
# that edge to the side named.
SIDE_YAW = {"+x": 0, "-z": 90, "-x": 180, "+z": 270}


def wall(name, i, j, side, y=0.0):
    L.put(name, i * T, y, j * T, SIDE_YAW[side])


def h(i, j):
    return (i * 7 + j * 13 + i * j * 3) % 11


# ---------------------------------------------------------------- floor
FLOOR_OUTER = ["Platform_Metal2", "Platform_Metal2", "Platform_Squares", "Platform_DarkPlates"]
for i in range(-K, K + 1):
    for j in range(-K, K + 1):
        if abs(i) <= 1 and abs(j) <= 1:
            continue  # under the deck
        ring = max(abs(i), abs(j))
        if ring == 2:
            name = "Platform_Squares"
        elif ring == K:
            name = "Platform_DarkPlates"
        else:
            name = FLOOR_OUTER[h(i, j) % len(FLOOR_OUTER)]
        L.put(name, i * T, 0, j * T, (h(i, j) % 4) * 90)
L.solid(0, -0.5, 0, 2 * EDGE + 2, 1, 2 * EDGE + 2)

# ---------------------------------------------------------------- outer walls (5 m: wall + top band)
for n in range(-K, K + 1):
    for side, (i, j) in (("+x", (K, n)), ("-x", (-K, n)), ("+z", (n, K)), ("-z", (n, -K))):
        if abs(n) == 1:
            low, top = "WallWindow_Straight", "TopWindow_Straight"
        elif abs(n) == 3:
            low, top = "WallAstra_Straight_Window", "TopCables_Straight"
        elif h(i, j) % 3 == 0:
            low, top = "WallAstra_Straight_Divided", "TopPlastic_Straight"
        else:
            low, top = "WallAstra_Straight", "TopCables_Straight"
        wall(low, i, j, side)
        wall(top, i, j, side)
for sx in (-1, 1):
    for sz in (-1, 1):
        L.put("Column_Round", sx * EDGE, 0, sz * EDGE)
# Invisible boundary (keeps players in; the walls are 5 m).
for s in (-1, 1):
    L.solid(s * (EDGE + 1), 6, 0, 2, 12, 2 * EDGE + 4)
    L.solid(0, 6, s * (EDGE + 1), 2 * EDGE + 4, 12, 2)

# ---------------------------------------------------------------- central deck
for i in (-1, 0, 1):
    for j in (-1, 0, 1):
        L.put("Platform_CenterPlate" if (i, j) == (0, 0) else "Platform_3Plates", i * T, DECK, j * T,
              90 if i else 0)
L.solid(0, DECK / 2, 0, 3 * T, DECK, 3 * T)
L.put("Platform_Round1", 0, DECK + 0.03, 0)
# Access: stairs north/south, ramps east/west. The pieces' high end is at their origin, which sits on the
# deck edge; they run 4 m outwards.
ACCESS = {(0, 2): ("Platform_Stairs_4Wide", 0), (0, -2): ("Platform_Stairs_4Wide", 180),
          (2, 0): ("Platform_Ramp_4Wide", 90), (-2, 0): ("Platform_Ramp_4Wide", 270)}
for (i, j), (name, yaw) in ACCESS.items():
    L.put(name, i * 3, 0, j * 3, yaw)
# Deck sides (2 m walls facing out) where there is no access.
for n in (-1, 0, 1):
    for (i, j), side in (((2, n), "-x"), ((-2, n), "+x"), ((n, 2), "-z"), ((n, -2), "+z")):
        if (i, j) in ACCESS:
            continue
        wall("ShortWall_Metal2_Straight", i, j, side)
# Rails on the deck edge (decoration; the deck is only 2 m high). A rail runs 4 m along -z from its
# origin (yaw 0) or along -x (yaw 90).
for s in (-1, 1):
    for a in (6, -2):
        L.put("Prop_Rail_4", s * 5.95, DECK, a, 0)
        L.put("Prop_Rail_4", a, DECK, s * 5.95, 90)
# Deck cover: crates, chests and two consoles.
L.put_on("Prop_Crate4", -4.2, DECK, -4.2, 15)
L.put_on("Prop_Crate4", 4.2, DECK, 4.2, 40)
L.put_on("Prop_Chest", 4.3, DECK, -4.4, 90)
L.put_on("Prop_Chest", -4.3, DECK, 4.4, 270)
L.put_on("Prop_Computer", 0, DECK, -1.6, 0)
L.put_on("Prop_Computer", 0, DECK, 1.6, 180)

# ---------------------------------------------------------------- corner bunkers
# Each quadrant: an L of 3 m walls built back to back (both faces show) with a column at the elbow.
# The leg along x has a doorway next to the elbow; the leg along z has a window section there.
for sx in (-1, 1):
    for sz in (-1, 1):
        # leg along x on the edge between rings 2 and 3 (z = sz * 10): doorway at i = 3, wall at i = 4
        wall("WallBand_Straight", sx * 4, sz * 2, "+z" if sz > 0 else "-z")
        wall("WallBand_Straight", sx * 4, sz * 3, "-z" if sz > 0 else "+z")
        L.put("Door_Frame_Square", sx * 12, 0, sz * 10, 0)
        # leg along z (x = sx * 10): window section at j = 3, wall at j = 4
        wall("WallWindow_Straight", sx * 2, sz * 3, "+x" if sx > 0 else "-x")
        wall("WallWindow_Straight", sx * 3, sz * 3, "-x" if sx > 0 else "+x")
        wall("WallBand_Straight", sx * 2, sz * 4, "+x" if sx > 0 else "-x")
        wall("WallBand_Straight", sx * 3, sz * 4, "-x" if sx > 0 else "+x")
        L.put("Column_Hollow", sx * 10, 0, sz * 10)
        # inside: crates and barrels
        L.put_on("Prop_Crate4", sx * 15.5, 0, sz * 15.5, 20)
        L.put_on("Prop_Crate4", sx * 15.5, 1.12, sz * 15.5, 50)
        L.put_on("Prop_Crate3", sx * 16.8, 0, sz * 15.2, 0)
        L.put_on("Prop_Barrel_Large", sx * 19.5, 0, sz * 13, 0)
        L.put_on("Prop_Barrel_Large", sx * 19, 0, sz * 13.8, 0)
        L.put_on("Prop_Light_Floor", sx * 13, 0, sz * 20.3, 0)

# ---------------------------------------------------------------- lanes (between the bunkers)
for s in (-1, 1):
    L.put("Column_Pipes", s * 14, 0, 0)
    L.put("Column_Pipes", 0, 0, s * 14)
    L.put_on("Prop_Crate4", s * 12, 0, 5.2, 10)
    L.put_on("Prop_Crate4", s * 12, 0, -5.2, 350)
    L.put_on("Prop_Crate4", 5.2, 0, s * 12, 80)
    L.put_on("Prop_Crate4", -5.2, 0, s * 12, 100)
    L.put_on("Prop_Chest", s * 18.5, 0, 0, 90)
    L.put_on("Prop_Chest", 0, 0, s * 18.5, 0)
    L.put_on("Prop_Computer", s * 21.2, 0, 4, 270 if s > 0 else 90)
    L.put_on("Prop_Computer", 4, 0, s * 21.2, 180 if s > 0 else 0)
    L.put_on("Prop_PipeHolder", s * 20.8, 0, -6, 90)
    L.put_on("Prop_PipeHolder", -6, 0, s * 20.8, 0)

# ---------------------------------------------------------------- floor markings and lights
for s in (-1, 1):
    for a in (-1, 1):
        L.put("Decal_Line_Straight", s * 6.4, 0.01, a * 4, 0)
        L.put("Decal_Line_Straight", a * 4, 0.01, s * 6.4, 90)
    L.put_on("Prop_Light_Floor", s * 7.0, 0, 2.6, 90)
    L.put_on("Prop_Light_Floor", 2.6, 0, s * 7.0, 0)

# ---------------------------------------------------------------- spawns (feet on the floor)
for sx in (-1, 1):
    for sz in (-1, 1):
        L.spawn(sx * 18, 0, sz * 18)
L.spawn(18, 0, 6)
L.spawn(-18, 0, -6)
L.spawn(6, 0, -18)
L.spawn(-6, 0, 18)

# ---------------------------------------------------------------- Snare Grenade pick-ups
L.pickup(0, DECK, 0)  # the contested one, on the deck
for sx in (-1, 1):
    for sz in (-1, 1):
        L.pickup(sx * 12.8, 0, sz * 13.2)  # just inside each bunker's doorway

# ---------------------------------------------------------------- collision overrides (piece space)
STAIRS = [(-2, 0, z * 0.5, 2, 2 - z * 0.25, z * 0.5 + 0.5) for z in range(8)]  # 8 steps of 0.25 m
SPECIAL = {
    "Platform_Stairs_4Wide": STAIRS,
    "Platform_Ramp_4Wide": STAIRS,
    # doorway: two posts and the lintel (opening 3.1 m wide, 3.2 m high)
    "Door_Frame_Square": [(-2.43, 0, -.25, -1.56, 5, .25), (1.56, 0, -.25, 2.43, 5, .25),
                          (-1.56, 3.2, -.25, 1.56, 5, .25)],
}
DECOR = {"Platform_Metal2", "Platform_Squares", "Platform_DarkPlates", "Platform_CenterPlate",
         "Platform_3Plates", "Platform_Round1", "Prop_Rail_4", "Decal_Line_Straight", "Prop_Light_Floor"}
MATERIALS = [
    ("M_Glass", (0.03, 0.07, 0.14), 0.8),
    ("M_Light", (1.0, 0.96, 0.88), 3.0),
    ("M_LightFade_Red", (1.0, 0.15, 0.08), 2.0),
    ("M_Decal_Screen", (0.9, 0.95, 1.0), 1.2),
    ("MI_Decal_Line", (0.9, 0.3, 0.02), 1.5),
]
L.build(ROOT, "station", "station_core.map", "Station Core",
        ["make_station.py", "From Quaternius' Modular SciFi MegaKit (CC0). 44 x 44 m hall: raised centre deck",
         "(stairs N/S, ramps E/W), four L-shaped corner bunkers, crates and pillars along the lanes."],
        special=SPECIAL, decor=DECOR, materials=MATERIALS, tex_dirs=[os.path.join(SRC, "Textures")],
        license_file=os.path.join(SRC, "License_Standard.txt"))
