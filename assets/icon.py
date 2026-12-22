#!/usr/bin/env python3
"""Draws the Wander icon. Run `python3 assets/icon.py` to rebuild assets/Wander.icns."""
import math, os, struct, subprocess, tempfile, zlib

SIZE = 2048  # drawn at twice the final size, so scaling down smooths the edges
HERE = os.path.dirname(os.path.abspath(__file__))

def mix(a, b, t):
    t = min(max(t, 0), 1)
    return tuple(x + (y - x) * t for x, y in zip(a, b))

def ridge(points, x):  # height of a line through the points; y grows downwards
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        if x0 <= x <= x1:
            y = y0 + (y1 - y0) * (x - x0) / (x1 - x0)
            return y + 0.006 * math.sin(x * 90) + 0.004 * math.sin(x * 211)  # rocky edge
    return 2

FAR = [(0, .58), (.14, .47), (.24, .53), (.40, .36), (.52, .50), (.66, .30), (.80, .48), (.90, .42), (1, .54)]
NEAR = [(0, .60), (.20, .66), (.34, .56), (.52, .70), (1, .72)]
TREES = [(.17, .83, .30), (.27, .86, .21), (.79, .84, .34), (.70, .88, .20), (.89, .87, .24)]  # x, base, height

def in_tree(x, y):
    for cx, base, tall in TREES:
        if abs(x - cx) > tall * .3 or y > base + .02 or y < base - tall:
            continue
        for i in range(3):  # three layers of branches
            top, bottom = base - tall + i * tall * .24, base - tall * .5 + i * tall * .23
            if top <= y <= bottom and abs(x - cx) <= (y - top) / (bottom - top) * tall * (.16 + .05 * i):
                return True
        if base - tall * .1 <= y and abs(x - cx) < tall * .025:
            return True
    return False

def scene(x, y):
    sun = math.hypot(x - .30, y - .28)
    c = mix((34, 70, 138), (248, 178, 120), y / .62)  # sky
    c = mix(c, (255, 214, 150), 1 - sun / .28)
    if sun < .085:
        c = (255, 238, 190)
    far = ridge(FAR, x)
    if y > far:
        snow = far + .075 + .022 * math.sin(x * 75)
        c = (244, 240, 244) if y < snow and far < .50 else mix((96, 104, 140), (150, 138, 160), (y - far) / .3)
    if y > ridge(NEAR, x):
        c = mix((52, 92, 82), (36, 70, 62), (y - .6) / .2)
    shore = .74 + .012 * math.sin(x * 9)
    if y > shore:
        c = mix((120, 150, 170), (28, 74, 108), (y - shore) / .2)
        if abs(x - .30) < .07 and math.sin(y * 260) > .55:  # sun on the water
            c = mix(c, (255, 224, 170), 1 - abs(x - .30) / .07)
    bank = .93 - .12 * (2 * x - 1) ** 2
    if y > bank:
        c = mix((44, 84, 42), (24, 50, 30), (y - bank) / .15)
    return (20, 44, 34) if in_tree(x, y) else c

def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

def draw(path):
    # macOS icons are a rounded square with a clear margin around it
    margin, radius = SIZE * 100 / 1024, SIZE * 185 / 1024
    inner = SIZE - 2 * margin
    rows = bytearray()
    for py in range(SIZE):
        rows.append(0)
        dy = max(margin + radius - py - .5, py + .5 - (SIZE - margin - radius), 0)
        for px in range(SIZE):
            dx = max(margin + radius - px - .5, px + .5 - (SIZE - margin - radius), 0)
            inside = margin <= px < SIZE - margin and margin <= py < SIZE - margin and dx * dx + dy * dy <= radius * radius
            if inside:
                rows += bytes(int(v) for v in scene((px + .5 - margin) / inner, (py + .5 - margin) / inner)) + b"\xff"
            else:
                rows += b"\0\0\0\0"
    header = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(rows))) + chunk(b"IEND", b""))

def sips(size, source, target):
    subprocess.run(["sips", "-z", str(size), str(size), source, "--out", target], check=True, capture_output=True)

with tempfile.TemporaryDirectory() as tmp:
    big = os.path.join(tmp, "big.png")
    draw(big)
    iconset = os.path.join(tmp, "Wander.iconset")
    os.mkdir(iconset)
    for points in (16, 32, 128, 256, 512):
        sips(points, big, f"{iconset}/icon_{points}x{points}.png")
        sips(points * 2, big, f"{iconset}/icon_{points}x{points}@2x.png")
    subprocess.run(["iconutil", "-c", "icns", iconset, "-o", os.path.join(HERE, "Wander.icns")], check=True)
    sips(1024, big, os.path.join(HERE, "icon.png"))
