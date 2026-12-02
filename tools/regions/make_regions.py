# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy", "shapely>=2.1"]
# ///
"""Regions file for the fork's -regions batch mode (dataobj/regions.h) from the real borders of Česko.

The owner's map is a scaled map of Česko. This script lays the okres and kraj borders of RÚIAN (from the
administrative-maps repo, build/raw/*.geojson in EPSG:5514) onto it:

1. Control points: game towns whose name is one real municipality, and the owner's village placeholders (a public
   service marker on a road piece with no connection, from the save export's "labels") matched by name to the nearest
   real municipality or part of one.
2. A piecewise-affine warp over the control points (Delaunay triangles in real coordinates), an affine fit outside.
3. Okres polygons dissolved from the municipalities, simplified as a coverage (shared borders stay shared), warped
   to tile corners. Kraj and the country are the okres' parents.

Usage (uv installs the dependencies):
  uv run tools/regions/make_regions.py --export game.json --ruian ../administrative-maps/build/raw --out regions.tsv
Writes the regions file, and next to it NAME.points.tsv (the control points and how well each fits).
"""
import argparse
import json
import math
import sys
from collections import defaultdict

import numpy as np
from scipy.spatial import Delaunay
import shapely
from shapely.geometry import shape, Polygon, MultiPolygon
from shapely.ops import unary_union, polylabel

# okres codes as the owner writes them in stop names ("Bystřice [BN]")
OKRES_CODES = {
	'Benešov': 'BN', 'Beroun': 'BE', 'Kladno': 'KD', 'Kolín': 'KO', 'Kutná Hora': 'KH', 'Mělník': 'ME',
	'Mladá Boleslav': 'MB', 'Nymburk': 'NB', 'Praha-východ': 'PH', 'Praha-západ': 'PZ', 'Příbram': 'PB',
	'Rakovník': 'RA', 'České Budějovice': 'CB', 'Český Krumlov': 'CK', 'Jindřichův Hradec': 'JH', 'Písek': 'PI',
	'Prachatice': 'PT', 'Strakonice': 'ST', 'Tábor': 'TA', 'Domažlice': 'DO', 'Klatovy': 'KT', 'Plzeň-město': 'PM',
	'Plzeň-jih': 'PJ', 'Plzeň-sever': 'PS', 'Rokycany': 'RO', 'Tachov': 'TC', 'Cheb': 'CH', 'Karlovy Vary': 'KV',
	'Sokolov': 'SO', 'Děčín': 'DC', 'Chomutov': 'CV', 'Litoměřice': 'LT', 'Louny': 'LN', 'Most': 'MO',
	'Teplice': 'TP', 'Ústí nad Labem': 'UL', 'Česká Lípa': 'CL', 'Jablonec nad Nisou': 'JN', 'Liberec': 'LB',
	'Semily': 'SM', 'Hradec Králové': 'HK', 'Jičín': 'JC', 'Náchod': 'NA', 'Rychnov nad Kněžnou': 'RK',
	'Trutnov': 'TU', 'Chrudim': 'CR', 'Pardubice': 'PA', 'Svitavy': 'SY', 'Ústí nad Orlicí': 'UO',
	'Havlíčkův Brod': 'HB', 'Jihlava': 'JI', 'Pelhřimov': 'PE', 'Třebíč': 'TR', 'Žďár nad Sázavou': 'ZR',
	'Blansko': 'BK', 'Brno-město': 'BM', 'Brno-venkov': 'BO', 'Břeclav': 'BV', 'Hodonín': 'HO', 'Vyškov': 'VY',
	'Znojmo': 'ZN', 'Jeseník': 'JE', 'Olomouc': 'OL', 'Prostějov': 'PV', 'Přerov': 'PR', 'Šumperk': 'SU',
	'Kroměříž': 'KM', 'Uherské Hradiště': 'UH', 'Vsetín': 'VS', 'Zlín': 'ZL', 'Bruntál': 'BR',
	'Frýdek-Místek': 'FM', 'Karviná': 'KA', 'Nový Jičín': 'NJ', 'Opava': 'OP', 'Ostrava-město': 'OV',
	'Praha': 'AB',
}
PRAHA_KRAJ = 19
# game town names that are written differently from the municipality
TOWN_ALIASES = {'Brandýs nad Labem - Stará Boleslav': 'Brandýs nad Labem-Stará Boleslav'}


def load(path):
	with open(path, encoding='utf-8') as f:
		return json.load(f)


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument('--export', required=True, help='JSON from simutrans -load NAME -export FILE')
	ap.add_argument('--ruian', required=True, help='administrative-maps/build/raw')
	ap.add_argument('--out', required=True)
	ap.add_argument('--country', default='Česko')
	ap.add_argument('--simplify', type=float, default=40.0, help='coverage simplification in metres')
	ap.add_argument('--match-km', type=float, default=15.0, help='how far a placeholder may lie from its namesake')
	args = ap.parse_args()

	game = load(args.export)
	R = args.ruian.rstrip('/') + '/'
	obce = load(R + 'obce.geojson')['features']
	casti = load(R + 'casti-obci.geojson')['features']
	okresy = {f['properties']['kod']: f['properties'] for f in load(R + 'okresy.geojson')['features']}
	kraje = {f['properties']['kod']: f['properties']['nazev'] for f in load(R + 'kraje.geojson')['features']}

	# --- names of real places: municipalities (centroid of the polygon) and their parts (points)
	places = defaultdict(list)          # name -> [(x, y, okres code)]
	obec_okres = {}
	obec_shapes = defaultdict(list)     # okres code -> shapes
	for f in obce:
		p = f['properties']
		g = shape(f['geometry'])
		okres = p['okres'] if p['okres'] in okresy else ('PRAHA' if p['nazev'] == 'Praha' else p['okres'])
		obec_okres[p['kod']] = okres
		# on one 5 m grid for all, so that neighbouring okresy keep sharing their border exactly
		obec_shapes[okres].append(shapely.set_precision(g.buffer(0), 5.0))
		c = g.centroid
		places[p['nazev']].append((c.x, c.y, okres))
	for f in casti:
		g = f.get('geometry')
		if g and g['type'] == 'Point':
			places[f['properties']['nazev']].append((g['coordinates'][0], g['coordinates'][1], obec_okres.get(f['properties'].get('obec'))))

	# --- control points: towns with one namesake, then placeholders near their namesake
	towns = [c for c in game['cities'] if not c['name'].startswith('Praha')]
	pairs = []
	town_okres = []     # towns with one real namesake take its okres, whatever tile their town hall is on
	for c in towns:
		n = TOWN_ALIASES.get(c['name'], c['name'])
		obec = [p for p in places.get(n, []) if p[2] is not None]
		names = set(o['properties']['nazev'] for o in obce if o['properties']['nazev'] == n)
		if len(names) == 1 and len([o for o in obce if o['properties']['nazev'] == n]) == 1:
			x, y, okres = obec[0]
			pairs.append(('town', c['name'], c['pos']['x'], c['pos']['y'], x, y))
			town_okres.append((c['pos']['x'], c['pos']['y'], okres))
	G = np.array([[p[2], p[3], 1.0] for p in pairs])
	X = np.array([[p[4], p[5]] for p in pairs])
	aff_gr = np.linalg.lstsq(G, X, rcond=None)[0]        # game -> real
	# towns whose name several municipalities share: the namesake nearest to where the affine fit puts the town
	matched = set((x, y) for x, y, _ in town_okres)
	for c in towns:
		if (c['pos']['x'], c['pos']['y']) in matched:
			continue
		n = TOWN_ALIASES.get(c['name'], c['name'])
		cand = [o for o in obce if o['properties']['nazev'] == n]
		if not cand:
			continue
		ex, ey = np.array([c['pos']['x'], c['pos']['y'], 1.0]) @ aff_gr
		best = min(cand, key=lambda o: shape(o['geometry']).centroid.distance(shapely.Point(ex, ey)))
		if shape(best['geometry']).centroid.distance(shapely.Point(ex, ey)) <= args.match_km * 1000:
			town_okres.append((c['pos']['x'], c['pos']['y'], obec_okres[best['properties']['kod']]))
			print(f'{c["name"]}: nearest of {len(cand)} namesakes', file=sys.stderr)
	placeholders = [l for l in game.get('labels', []) if l['owner_id'] == 1 and l['road_ribi'] == 0 and l['text']]
	for l in placeholders:
		gx, gy = l['pos']['x'], l['pos']['y']
		ex, ey = np.array([gx, gy, 1.0]) @ aff_gr
		cand = places.get(l['text'].strip(), [])
		if not cand:
			continue
		b = min(cand, key=lambda p: (p[0] - ex) ** 2 + (p[1] - ey) ** 2)
		if math.hypot(b[0] - ex, b[1] - ey) <= args.match_km * 1000:
			pairs.append(('village', l['text'], gx, gy, b[0], b[1]))
	# one point per real place (several placeholders of one name would pull it apart)
	seen = {}
	for p in pairs:
		seen.setdefault((round(p[4]), round(p[5])), p)
	pairs = list(seen.values())
	G = np.array([[p[2], p[3]] for p in pairs], float)
	X = np.array([[p[4], p[5]] for p in pairs], float)
	aff_rg = np.linalg.lstsq(np.c_[X, np.ones(len(X))], G, rcond=None)[0]   # real -> game
	# a frame far outside the control points, placed by the affine fit, so that the warp stays continuous out to the
	# country's border instead of jumping to the affine fit at the edge of the triangles
	lo, hi = X.min(axis=0) - 80000, X.max(axis=0) + 80000
	frame = [(lo[0] + (hi[0] - lo[0]) * t, y) for t in np.linspace(0, 1, 9) for y in (lo[1], hi[1])] + \
		[(x, lo[1] + (hi[1] - lo[1]) * t) for t in np.linspace(0, 1, 9)[1:-1] for x in (lo[0], hi[0])]
	frame = np.array(frame)
	n_control = len(X)
	X = np.r_[X, frame]
	G = np.r_[G, np.c_[frame, np.ones(len(frame))] @ aff_rg]
	# a control point matched to the wrong place (or placed out of order) folds the warp over itself: a border then
	# crosses itself and leaves holes. Drop the point most of the folded triangles share until none is left.
	dropped = []
	while True:
		tri = Delaunay(G)
		v = tri.simplices
		def area(P):
			a, b, c = P[v[:, 0]], P[v[:, 1]], P[v[:, 2]]
			return (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
		ar, ag = area(X), area(G)
		orient = np.sign(np.median(np.sign(ar * ag)))
		bad = np.sign(ar * ag) != orient
		if not bad.any():
			break
		counts = np.bincount(v[bad].ravel(), minlength=len(X))
		counts[n_control:] = 0     # the frame stays
		worst = int(np.argmax(counts))
		if counts[worst] == 0:
			break
		dropped.append(pairs[worst])
		X = np.delete(X, worst, axis=0)
		G = np.delete(G, worst, axis=0)
		del pairs[worst]
		n_control -= 1
	if dropped:
		print(f'dropped {len(dropped)} control points that fold the map: ' + ', '.join(f'{p[1]} ({p[2]},{p[3]})' for p in dropped[:40]), file=sys.stderr)

	def to_real(pts):
		"""game tile coordinates -> real (EPSG:5514), piecewise affine over the control points"""
		pts = np.asarray(pts, float)
		out = np.c_[pts, np.ones(len(pts))] @ aff_gr
		s = tri.find_simplex(pts)
		inside = s >= 0
		if inside.any():
			T = tri.transform[s[inside]]
			b = np.einsum('ijk,ik->ij', T[:, :2, :], pts[inside] - T[:, 2, :])
			bc = np.c_[b, 1 - b.sum(axis=1)]
			out[inside] = np.einsum('ij,ijk->ik', bc, X[tri.simplices[s[inside]]])
		return out

	# leave-one-out check of the warp on the control points (game -> real, in tiles of about 77 m)
	errs = []
	for i in range(0, n_control, max(1, n_control // 300)):
		m = np.ones(len(X), bool)
		m[i] = False
		t2 = Delaunay(G[m])
		s = t2.find_simplex(G[i])
		if s < 0:
			continue
		T = t2.transform[s]
		b = T[:2] @ (G[i] - T[2])
		bc = np.r_[b, 1 - b.sum()]
		errs.append(np.hypot(*(bc @ X[m][t2.simplices[s]] - X[i])) / 77.0)
	print(f'control points: {len(pairs)} ({sum(p[0] == "town" for p in pairs)} towns); '
		f'held-out error median {np.median(errs):.1f} tiles, 90 % {np.percentile(errs, 90):.1f} tiles', file=sys.stderr)

	# --- the okres of every tile: its centre warped to the real map and looked up there; tiles of the country that
	# fall in no okres (the municipalities do not tile it exactly) take the nearest okres
	codes = sorted(obec_shapes, key=str)
	polys = [clean(shapely.union_all(obec_shapes[c], grid_size=5.0)) for c in codes]
	country = unary_union(polys)
	country = unary_union([Polygon(p.exterior) for p in (country.geoms if hasattr(country, 'geoms') else [country]) if p.area > 1e7])
	shapely.prepare(country)
	for p in polys:
		shapely.prepare(p)
	Wmap, Hmap = game['meta']['map']['width'], game['meta']['map']['height']
	g0 = np.floor(G[:n_control].min(axis=0)).astype(int) - 400
	g1 = np.ceil(G[:n_control].max(axis=0)).astype(int) + 400
	x0, y0 = max(g0[0], 0), max(g0[1], 0)
	x1, y1 = min(g1[0], Wmap), min(g1[1], Hmap)
	grid = np.zeros((y1 - y0, x1 - x0), np.uint8)
	inside = np.zeros_like(grid, bool)
	bounds = np.array([p.bounds for p in polys])
	xs = np.arange(x0, x1) + 0.5
	for ya in range(y0, y1, 64):
		yb = min(ya + 64, y1)
		gx, gy = np.meshgrid(xs, np.arange(ya, yb) + 0.5)
		r = to_real(np.c_[gx.ravel(), gy.ravel()])
		rx, ry = r[:, 0], r[:, 1]
		inc = shapely.contains_xy(country, rx, ry)
		got = np.zeros(len(rx), np.uint8)
		if inc.any():
			lo, hi = r[inc].min(axis=0), r[inc].max(axis=0)
			for i, bb in enumerate(bounds):
				if bb[0] > hi[0] or bb[2] < lo[0] or bb[1] > hi[1] or bb[3] < lo[1]:
					continue
				cand = inc & (got == 0) & (rx >= bb[0]) & (rx <= bb[2]) & (ry >= bb[1]) & (ry <= bb[3])
				if cand.any():
					idx = np.nonzero(cand)[0]
					hit = shapely.contains_xy(polys[i], rx[idx], ry[idx])
					got[idx[hit]] = i + 1
		grid[ya - y0:yb - y0] = got.reshape(yb - ya, x1 - x0)
		inside[ya - y0:yb - y0] = inc.reshape(yb - ya, x1 - x0)
	missing = inside & (grid == 0)
	if missing.any():
		from scipy.ndimage import distance_transform_edt
		_, (iy, ix) = distance_transform_edt(grid == 0, return_indices=True)
		grid[missing] = grid[iy[missing], ix[missing]]
	print(f'tiles: {int(inside.sum())} in the country, {int(missing.sum())} of them filled from the nearest okres', file=sys.stderr)

	region_lines = []
	rings_out = []
	region_lines.append((1, 0, 'CZ', None, args.country))
	kraj_ids = {}
	okres_ids = {}
	okres_of_kraj = defaultdict(list)
	for i, c in enumerate(codes):
		kraj = PRAHA_KRAJ if c == 'PRAHA' else okresy[c]['vusc']
		okres_of_kraj[kraj].append((c, i + 1))
	next_id = 2
	for kraj in sorted(okres_of_kraj, key=lambda k: kraje[k]):
		kraj_ids[kraj] = next_id
		region_lines.append((next_id, 1, '', label_tile(np.isin(grid, [v for _, v in okres_of_kraj[kraj]]), x0, y0), kraje[kraj]))
		next_id += 1
		for c, v in sorted(okres_of_kraj[kraj], key=lambda cv: okres_name(cv[0], okresy)):
			name = okres_name(c, okresy)
			oid = next_id
			okres_ids[c] = oid
			next_id += 1
			mask = grid == v
			region_lines.append((oid, kraj_ids[kraj], OKRES_CODES.get(name, ''), label_tile(mask, x0, y0), name))
			for ring in trace_rings(mask):
				rings_out.append((oid, [(x + x0, y + y0) for x, y in ring]))

	with open(args.out, 'w', encoding='utf-8') as f:
		f.write('# regions of Česko from RÚIAN, laid onto the map by tools/regions/make_regions.py\n')
		f.write('level\t1\tCountry\nlevel\t2\tRegion\nlevel\t3\tArea\n')
		for rid, parent, code, label, name in region_lines:
			lx, ly = label if label else ('-', '-')
			f.write(f'region\t{rid}\t{parent}\t{code or "-"}\t{lx}\t{ly}\t{name}\n')
		for rid, corners in rings_out:
			f.write(f'ring\t{rid}\t' + ' '.join(f'{x},{y}' for x, y in corners) + '\n')
		f.write('# towns with one real namesake: its okres\n')
		for x, y, okres in town_okres:
			if okres in okres_ids:
				f.write(f'city\t{x}\t{y}\t{okres_ids[okres]}\n')
	with open(args.out + '.points.tsv', 'w', encoding='utf-8') as f:
		f.write('kind\tname\tgame_x\tgame_y\treal_x\treal_y\n')
		for p in pairs:
			f.write('\t'.join(str(v) for v in p) + '\n')
	print(f'{len(region_lines)} regions, {len(rings_out)} rings, {sum(len(c) for _, c in rings_out)} points -> {args.out}', file=sys.stderr)


def close_gaps(polys):
	"""the municipalities do not tile the country exactly: every gap between okresy goes to the okres it shares the
	longest border with, and overlaps go to the first, so that the okresy form a coverage (no gaps, no overlaps)"""
	from shapely.strtree import STRtree
	country = unary_union(polys)
	parts = country.geoms if hasattr(country, 'geoms') else [country]
	filled = unary_union([Polygon(p.exterior) for p in parts if p.area > 1e7])
	gaps = filled.difference(country)
	gaps = [g for g in (gaps.geoms if hasattr(gaps, 'geoms') else [gaps]) if not g.is_empty and g.area > 0]
	tree = STRtree(polys)
	extra = defaultdict(list)
	for g in gaps:
		ring = g.buffer(10)
		best, best_len = None, 0.0
		for i in tree.query(ring):
			shared = ring.intersection(polys[i]).area
			if shared > best_len:
				best, best_len = i, shared
		if best is not None:
			extra[best].append(g)
	out = []
	taken = None
	for i, p in enumerate(polys):
		if extra[i]:
			p = unary_union([p] + extra[i])
		if taken is not None:
			p = p.difference(taken)
		p = clean(p.buffer(0))
		out.append(p)
		taken = p if taken is None else taken.union(p)
	print(f'closed {len(gaps)} gaps between okresy', file=sys.stderr)
	return out


def clean(geom, min_area=2e5):
	"""drops the slivers a union of municipalities leaves: parts and holes under min_area square metres"""
	parts = geom.geoms if hasattr(geom, 'geoms') else [geom]
	keep = []
	for p in parts:
		if not isinstance(p, Polygon) or p.area < min_area:
			continue
		holes = [h for h in p.interiors if Polygon(h).area >= min_area]
		keep.append(Polygon(p.exterior, holes))
	return keep[0] if len(keep) == 1 else MultiPolygon(keep)


def label_tile(mask, x0, y0):
	"""the tile of the region farthest from its border (where its name is drawn)"""
	if not mask.any():
		return None
	from scipy.ndimage import distance_transform_edt
	ys, xs = np.nonzero(mask)
	a, b, c, d = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
	dist = distance_transform_edt(np.pad(mask[a:b, c:d], 1))[1:-1, 1:-1]
	y, x = np.unravel_index(np.argmax(dist), dist.shape)
	return (int(x + c + x0), int(y + a + y0))


def trace_rings(mask):
	"""the outlines of a tile mask as closed rings of tile corners (along tile edges, so neighbouring regions share
	every edge exactly); straight runs are merged"""
	if not mask.any():
		return []
	ys, xs = np.nonzero(mask)
	a, b, c, d = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
	m = np.pad(mask[a:b, c:d], 1)
	h, w = m.shape
	nxt = defaultdict(list)
	core = m[1:-1, 1:-1]
	# directed edges around each tile of the mask, clockwise on the screen (y down); kept where the neighbour is out
	for dy, dx, e0, e1 in ((-1, 0, (0, 0), (1, 0)), (0, 1, (1, 0), (1, 1)), (1, 0, (1, 1), (0, 1)), (0, -1, (0, 1), (0, 0))):
		out = core & ~m[1 + dy:h - 1 + dy, 1 + dx:w - 1 + dx]
		ty, tx = np.nonzero(out)
		for y, x in zip(ty.tolist(), tx.tolist()):
			p = (x + e0[0] + c - 0, y + e0[1] + a)
			q = (x + e1[0] + c, y + e1[1] + a)
			nxt[p].append(q)
	rings = []
	while nxt:
		start = next(iter(nxt))
		ring = [start]
		p = start
		while True:
			q = nxt[p].pop()
			if not nxt[p]:
				del nxt[p]
			if q == start:
				break
			ring.append(q)
			p = q
		# merge straight runs
		merged = []
		n = len(ring)
		for i in range(n):
			pa, pb, pc = ring[i - 1], ring[i], ring[(i + 1) % n]
			if (pb[0] - pa[0]) * (pc[1] - pb[1]) - (pb[1] - pa[1]) * (pc[0] - pb[0]) != 0:
				merged.append(pb)
		if len(merged) >= 4:
			rings.append(merged)
	return rings


def okres_name(code, okresy):
	return 'Praha' if code == 'PRAHA' else okresy[code]['nazev']


def poly_rings(poly):
	parts = poly.geoms if isinstance(poly, MultiPolygon) else [poly]
	for p in parts:
		if p.is_empty:
			continue
		yield p.exterior
		yield from p.interiors


def label_point(poly, warp):
	parts = poly.geoms if isinstance(poly, MultiPolygon) else [poly]
	big = max(parts, key=lambda p: p.area)
	pt = polylabel(big, tolerance=200)
	x, y = warp(np.array([[pt.x, pt.y]]))[0]
	return (int(round(x)), int(round(y)))


def drop_collinear(c):
	out = []
	n = len(c)
	for i in range(n):
		a, b, d = c[i - 1], c[i], c[(i + 1) % n]
		if (b[0] - a[0]) * (d[1] - b[1]) - (b[1] - a[1]) * (d[0] - b[0]) != 0:
			out.append(b)
	return out


if __name__ == '__main__':
	main()
