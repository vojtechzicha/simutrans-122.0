#!/usr/bin/env python3
"""Placeholder images for the fork's stand-bay road stops (pak128). Test art only: the real objects are drawn in the
pakset repo (VZ-BusStations-road). Row 0: a both-sides tile, N-S and E-W; row 1: the mixed and one-side tiles, by the
side of their stand (0 east, 1 north, 2 west, 3 south); row 2: the toolbar icons (top left 32x32). Bays are marked as
coloured kerb strips: blue = stand bay, grey = waiting bay. Only needs the Python standard library.
"""
import struct
import zlib

TILE = 128
TRANSPARENT = (231, 255, 255)  # simutrans transparent colour
STAND, WAIT, KERB = (31, 111, 209), (150, 150, 150), (200, 200, 200)


def png(path, width, height, pixels):
	raw = b''.join(b'\x00' + bytes(v for p in pixels[y*width:(y+1)*width] for v in p) for y in range(height))
	def chunk(kind, data):
		return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
	with open(path, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n')
		f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)))
		f.write(chunk(b'IDAT', zlib.compress(raw, 9)))
		f.write(chunk(b'IEND', b''))


W, H = 4 * TILE, 3 * TILE
pix = [TRANSPARENT] * (W * H)


def put(x, y, c):
	if 0 <= x < W and 0 <= y < H:
		pix[y * W + x] = c


def strip(ox, oy, side, c):
	"""a kerb strip along one side of the tile's diamond (side 0 east, 1 north, 2 west, 3 south)"""
	# the diamond of a flat tile: top (64,64), right (127,96), bottom (64,127), left (0,96)
	corners = {0: ((64, 64), (127, 96)), 1: ((0, 96), (64, 64)), 2: ((0, 96), (64, 127)), 3: ((64, 127), (127, 96))}
	(x0, y0), (x1, y1) = corners[side]
	for t in range(0, 101):
		x = x0 + (x1 - x0) * t / 100
		y = y0 + (y1 - y0) * t / 100
		for d in range(-2, 3):
			put(ox + int(x), oy + int(y) + d, c)


# row 0: both sides, both stands (layout 0: N-S road, kerbs east and west; layout 1: E-W road, north and south)
strip(0, 0, 0, STAND); strip(0, 0, 2, STAND)
strip(TILE, 0, 1, STAND); strip(TILE, 0, 3, STAND)
# row 1: mixed, stand on the side of the layout and a waiting bay opposite
for layout in range(4):
	strip(layout * TILE, TILE, layout, STAND)
	strip(layout * TILE, TILE, (layout + 2) % 4, WAIT)
# row 2: icons (stand bay, mixed) and the one-side tiles in row 2 columns 2..3 are not needed: the one-side object
# reuses row 1 with a kerb only
for i, (a, b) in enumerate(((STAND, STAND), (STAND, WAIT))):
	ox, oy = i * TILE, 2 * TILE
	for y in range(6, 26):
		for x in range(4, 28):
			put(ox + x, oy + y, (60, 60, 60))
	for y in range(6, 26):
		for x in range(4, 8):
			put(ox + x, oy + y, a)
		for x in range(24, 28):
			put(ox + x, oy + y, b)
png('standbays.png', W, H, pix)
