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
		obec_shapes[okres].append(g.buffer(0))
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
	tri = Delaunay(X)

	def warp(pts):
		pts = np.asarray(pts, float)
		out = np.c_[pts, np.ones(len(pts))] @ aff_rg
		s = tri.find_simplex(pts)
		inside = s >= 0
		if inside.any():
			T = tri.transform[s[inside]]
			b = np.einsum('ijk,ik->ij', T[:, :2, :], pts[inside] - T[:, 2, :])
			bc = np.c_[b, 1 - b.sum(axis=1)]
			out[inside] = np.einsum('ij,ijk->ik', bc, G[tri.simplices[s[inside]]])
		return out

	# leave-one-out check of the warp on the villages
	errs = []
	for i in range(0, n_control, max(1, n_control // 300)):
		m = np.ones(len(X), bool)
		m[i] = False
		t2 = Delaunay(X[m])
		s = t2.find_simplex(X[i])
		if s < 0:
			continue
		T = t2.transform[s]
		b = T[:2] @ (X[i] - T[2])
		bc = np.r_[b, 1 - b.sum()]
		errs.append(np.hypot(*(bc @ G[m][t2.simplices[s]] - G[i])))
	print(f'control points: {len(pairs)} ({sum(p[0] == "town" for p in pairs)} towns); '
		f'held-out error median {np.median(errs):.1f} tiles, 90 % {np.percentile(errs, 90):.1f} tiles', file=sys.stderr)

	# --- okres polygons as a coverage, simplified together, warped to tile corners
	codes = sorted(obec_shapes, key=str)
	polys = [clean(shapely.union_all(obec_shapes[c], grid_size=5.0)) for c in codes]
	polys = list(shapely.coverage_simplify(polys, args.simplify))
	rings_out = []
	region_lines = []
	# the tree: country 1, then each kraj, then its okresy
	region_lines.append((1, 0, 'CZ', None, args.country))
	kraj_ids = {}
	okres_ids = {}
	okres_of_kraj = defaultdict(list)
	for c, poly in zip(codes, polys):
		kraj = PRAHA_KRAJ if c == 'PRAHA' else okresy[c]['vusc']
		okres_of_kraj[kraj].append((c, poly))
	next_id = 2
	for kraj in sorted(okres_of_kraj, key=lambda k: kraje[k]):
		kraj_poly = unary_union([p for _, p in okres_of_kraj[kraj]])
		kraj_ids[kraj] = next_id
		region_lines.append((next_id, 1, '', label_point(kraj_poly, warp), kraje[kraj]))
		next_id += 1
		for c, poly in sorted(okres_of_kraj[kraj], key=lambda cp: okres_name(cp[0], okresy)):
			name = okres_name(c, okresy)
			oid = next_id
			okres_ids[c] = oid
			next_id += 1
			region_lines.append((oid, kraj_ids[kraj], OKRES_CODES.get(name, ''), label_point(poly, warp), name))
			for ring in poly_rings(poly):
				pts = warp(np.array(ring.coords[:-1]))
				corners = []
				for x, y in np.rint(pts).astype(int):
					if not corners or corners[-1] != (x, y):
						corners.append((x, y))
				while len(corners) > 1 and corners[0] == corners[-1]:
					corners.pop()
				corners = drop_collinear(corners)
				if len(corners) >= 3:
					rings_out.append((oid, corners))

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
