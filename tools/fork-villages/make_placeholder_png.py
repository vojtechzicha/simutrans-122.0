#!/usr/bin/env python3
"""Placeholder images for the fork's village halls (pak128). Test art only: the real halls are drawn in the pakset repo
(VZ-VillageHalls-city). One column per layout (0 front south, 1 east, 2 north, 3 west), row 0 summer, row 1 snow; the
front is the red edge. Two files: old.png (ochre) and new.png (grey). Only needs the Python standard library.
"""
import struct
import zlib

TILE = 128
TRANSPARENT = (231, 255, 255)  # simutrans transparent colour
FRONT, SNOW = (200, 30, 30), (245, 245, 250)


def png(path, width, height, pixels):
	raw = b''.join(b'\x00' + bytes(v for p in pixels[y*width:(y+1)*width] for v in p) for y in range(height))
	def chunk(kind, data):
		return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data) & 0xffffffff)
	with open(path, 'wb') as f:
		f.write(b'\x89PNG\r\n\x1a\n')
		f.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)))
		f.write(chunk(b'IDAT', zlib.compress(raw, 9)))
		f.write(chunk(b'IEND', b''))


# edges of a flat tile's diamond by the side they face: top (64,64), right (127,96), bottom (64,127), left (0,96)
EDGES = {0: ((0, 96), (64, 127)), 1: ((64, 127), (127, 96)), 2: ((64, 64), (127, 96)), 3: ((0, 96), (64, 64))}


def make(path, wall, roof):
	W, H = 4 * TILE, 2 * TILE
	pix = [TRANSPARENT] * (W * H)

	def put(x, y, c):
		if 0 <= x < W and 0 <= y < H:
			pix[y * W + x] = c

	for season in range(2):
		for layout in range(4):
			ox, oy = layout * TILE, season * TILE
			# a block: walls from the ground diamond 30 pixels up, a roof diamond on top
			for x in range(16, 112):
				half = 24 - abs(x - 64) * 24 // 48
				for y in range(96 - half - 30, 96 + half + 1):
					top = y < 96 - half - 30 + 2 * half + 1
					put(ox + x, oy + y, (SNOW if season else roof) if top else wall)
			(x0, y0), (x1, y1) = EDGES[layout]
			# the front: a red strip along the ground edge on that side, pulled in to the block
			for t in range(25, 76):
				x = x0 + (x1 - x0) * t / 100
				y = y0 + (y1 - y0) * t / 100
				x = 64 + (x - 64) * 0.75
				y = 96 + (y - 96) * 0.75
				for d in range(-3, 1):
					put(ox + int(x), oy + int(y) + d, FRONT)
	png(path, W, H, pix)


make('old.png', (190, 150, 60), (150, 60, 40))
make('new.png', (150, 150, 150), (80, 80, 90))
