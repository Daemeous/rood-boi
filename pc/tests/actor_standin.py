#!/usr/bin/env python3
"""An original stand-in model for the actor material tests and proof pictures: a small skinned figure of plate-like and stone-like parts, written as a
character file (SHP) in the game's format. No game art: the shape, the texture and the palette are made here.

    python3 pc/tests/actor_standin.py OUT.SHP        write the file

The figure lies along +x in the armature's zero pose (the bones' children sit a bone length along +x, as the game's models do) and is meant to be turned
upright for display (studio orient). Bones: 0 root, 1 base (stone), 2 torso (plate), 3 and 4 the left arm and forearm (plate), 5 and 6 the right ones,
7 head (stone). Every limb box has its near corners on one bone and its far corners on the next, so a third of its faces are triangles whose corners sit in
two bones' frames (the seams the detail projection has to carry); the base and head are single-bone boxes.

The texture is 128 x 128, 8 bits: the plate region is the top left quarter (a smooth bluish-grey ramp with faint noise; its left half is on the boxes
with seam triangles, its right half on the forearms, whose triangles all sit on one bone), the stone region the top right quarter (grey-brown with blotches), trim (a warm brown) the lower half. A model's palette key is what its textures index, so these regions can be
told apart by their colours."""
import struct
import sys

import numpy as np

BONES = [  # (parent, length): a child sits -length along +x from its parent's origin
    (0xFF, 0), (0, -60), (1, -80), (2, -50), (3, -40), (2, -50), (5, -40), (2, -40),
]
PLATE, FLAT, STONE, TRIM = "plate", "flat", "stone", "trim"
# plate: the boxes with seam triangles (torso, upper arms), flat: the forearms (every triangle on one bone): two halves of the plate quarter, one ramp
REGION = {PLATE: (0, 0, 32, 64), FLAT: (32, 0, 64, 64), STONE: (64, 0, 128, 64), TRIM: (0, 64, 128, 128)}


def bgr15(r, g, b):
    return (min(31, r) | min(31, g) << 5 | min(31, b) << 10) | 0x8000


def texture():
    rng = np.random.default_rng(7)
    tex = np.zeros((128, 128), np.uint8)
    y, x = np.mgrid[0:128, 0:128]
    # plate: 12 ramp steps along the diagonal, a little noise: indices 1..12
    ramp = ((x + y) * 12 // 128).clip(0, 11)
    noise = rng.integers(-1, 2, (128, 128))
    tex[0:64, 0:64] = (1 + (ramp[0:64, 0:64] // 2 + noise[0:64, 0:64]).clip(0, 5) + (ramp[0:64, 0:64] % 2) * 0)
    # stone: 8 blotchy browns: indices 13..20
    blot = (rng.random((16, 16)) * 8).astype(int).repeat(4, 0).repeat(4, 1)
    tex[0:64, 64:128] = 13 + (blot + noise[0:64, 64:128]).clip(0, 7)
    # trim: 4 warm browns 21..24
    tex[64:128, :] = 21 + ((x[64:128, :] // 8 + y[64:128, :] // 8) % 4)
    palette = [0] * 32
    for i in range(6):  # plate ramp, bluish-grey, light to dark
        v = 24 - i * 3
        palette[1 + i] = bgr15(v - 4, v - 1, v + 3 if v + 3 < 32 else 31)
    for i in range(8):  # stone: grey-brown
        v = 20 - i
        palette[13 + i] = bgr15(v, v - 2, v - 5)
    for i in range(4):  # trim
        palette[21 + i] = bgr15(18 - i * 2, 10 - i, 5)
    palette[0] = bgr15(0, 0, 0)
    return tex, palette


def build():
    """Vertices per bone, faces as indices, the figure's records."""
    verts, faces = [], []  # verts: (bone, x, y, z); faces: (indices[4], region)

    def box(near, far, length, y0, y1, z0, z1, region, double_far_bone=True):
        """A box spanning one bone's length: corners at the bone's origin on `near`, at the far end on `far` (its origin, x 0) or on the same bone
        (x = length) when far == near."""
        base = len(verts)
        for x, bone in ((0, near), (length if far == near else 0, far)):
            for y, z in ((y0, z0), (y1, z0), (y1, z1), (y0, z1)):
                verts.append((bone, x, y, z))
        ring = [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]
        for r in ring:
            a, b, c, d = (base + i for i in r)
            faces.append(((a, b, d, c), region))  # quad corner order 0, 1, 3, 2 around: (a, b, c', d')

    box(1, 1, 60, -22, 22, -22, 22, STONE)  # base
    box(2, 3, 80, -26, 26, -20, 20, PLATE)  # torso: far corners on the arms' bone frame (3 is a child of 2 at the torso's end)
    box(3, 4, 50, 30, 46, -10, 10, PLATE)  # left arm
    box(4, 4, 40, 30, 46, -9, 9, FLAT)  # left forearm
    box(5, 6, 50, -46, -30, -10, 10, PLATE)  # right arm
    box(6, 6, 40, -46, -30, -9, 9, FLAT)  # right forearm
    box(7, 7, 40, -14, 14, -14, 14, STONE)  # head
    box(1, 2, 60, -10, 10, 22, 30, TRIM)  # a trim strip across the base to the torso (seam triangles on a small part)
    return verts, faces


def shp():
    verts, faces = build()
    order = sorted(range(len(verts)), key=lambda i: (verts[i][0], i))  # vertices grouped by bone, as the file stores them
    new = {old: n for n, old in enumerate(order)}
    sv = [verts[i] for i in order]
    groups = []
    for n, v in enumerate(sv):
        if n == len(sv) - 1 or sv[n + 1][0] != v[0]:
            groups.append(((n + 1) << 16) | v[0])
    tex, palette = texture()
    records = []
    for idx, region in faces:
        x0, y0, x1, y1 = REGION[region]
        # the four corners' texture coordinates: the region's corners (a, b, c, d around), offsets by 4 bytes a vertex
        uvs = [(x0, y0), (x1 - 1, y0), (x0, y1 - 1), (x1 - 1, y1 - 1)]
        o = [new[i] * 4 for i in idx]
        w = [0x2C | (20 << 8) | (1 << 16),  # quad, 20 bytes, double-sided
             o[0] | o[1] << 16, o[2] | o[3] << 16,
             (uvs[0][0] | uvs[0][1] << 8) | (uvs[1][0] | uvs[1][1] << 8) << 16,
             (uvs[2][0] | uvs[2][1] << 8) | (uvs[3][0] | uvs[3][1] << 8) << 16]
        records.extend(w)
    nb, ng = len(BONES), len(groups)
    model = bytearray(0x40 + 16 * nb)
    at = len(model)
    gat = at
    model += struct.pack("<%dI" % ng, *groups)
    vat = len(model)
    for _, x, y, z in sv:
        model += struct.pack("<hhhh", x, y, z, 0)
    rat = len(model)
    model += struct.pack("<%dI" % len(records), *records)
    struct.pack_into("<III", model, 0x34, gat, vat, rat)
    for i, (parent, length) in enumerate(BONES):
        struct.pack_into("<HxxB", model, 0x40 + 16 * i, length & 0xFFFF, parent)
    head = bytearray(0xF8)
    head[4], head[5] = nb, ng
    struct.pack_into("<HHH", head, 6, 0, 0, len(faces))  # triangles, quads, others (the faces are "others": quads with flags)
    struct.pack_into("<i", head, 0xF4, len(model))
    # one animation of one frame, every track the zero vector (the armature's own pose): the table is its data offset, its index offset, the record
    # (frames, 0xFF "own keys", flags, events offset, root track, root motion track, a turn and a scale offset for each bone), the index and the data
    stride = nb * 4 + 10
    record = struct.pack("<HBBHHH", 1, 0xFF, 0, 0, 0, 0) + bytes(2 * nb * 2)
    assert len(record) == stride
    table = struct.pack("<II", 8 + stride + 1, 8 + stride) + record + bytes([0]) + bytes(8)
    seq = bytes([1, nb & 255, nb >> 8, 0]) + struct.pack("<I", len(table)) + table
    body = bytes([1, 64, 64, len(palette)]) + struct.pack("<%dH" % (2 * len(palette)), *(palette + palette)) + tex.tobytes()
    return bytes(head) + bytes(model) + seq + struct.pack("<I", len(body)) + body


if __name__ == "__main__":
    open(sys.argv[1], "wb").write(shp())
