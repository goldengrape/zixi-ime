"""Create a small transparent multi-size Windows icon without dependencies."""
import struct
from pathlib import Path

SIZES = (16, 20, 24, 32, 40, 48)
# A monochrome "双" glyph designed on a 16x16 grid.
GLYPH = (
    "................",
    "................",
    "................",
    "..#####.######..",
    "......#......#..",
    "..#...#.#....#..",
    "...#..#..#...#..",
    "...#.#...#..#...",
    "....#.....##....",
    "....#.....##....",
    "...#.#...#..#...",
    "..#...#.#....#..",
    ".#.....#......#.",
    "................",
    "................",
    "................",
)


def bitmap(n):
    b = bytearray()
    for y in range(n - 1, -1, -1):
        for x in range(n):
            a = 255 if GLYPH[y * 16 // n][x * 16 // n] == "#" else 0
            b.extend((12, 12, 12, a))
    stride = ((n + 31) // 32) * 4
    masks = bytearray(stride * n)
    for i in range(n * n):
        if b[i * 4 + 3] == 0:
            row, col = divmod(i, n)
            masks[row * stride + col // 8] |= 128 >> (col % 8)
    return struct.pack("<IiiHHIIiiII",40,n,n*2,1,32,0,len(b),0,0,0,0) + b + masks


out = bytearray(struct.pack("<HHH", 0, 1, len(SIZES)))
offset = 6 + 16 * len(SIZES)
payload = bytearray()
for n in SIZES:
    icon = bitmap(n)
    out += struct.pack("<BBBBHHII", n, n, 0, 0, 1, 32, len(icon), offset)
    payload += icon
    offset += len(icon)
Path(__file__).with_name("hlime.ico").write_bytes(out + payload)
