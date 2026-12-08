# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy", "shapely>=2.1", "pillow", "pyproj"]
# ///
"""Where every house and village hall of the game lies in the real borders (tools/borders/run.sh runs it).

Usage: uv run analyze.py WORK OUT  (WORK: buildings.tsv, game.json, ruian/; OUT gets result.pkl)

Inputs: buildings.tsv (harness buildingdump), game.json (-export), RÚIAN layers.
Rule (owner, 8 Dec 2026):
  a building's real obec -> the game town of that obec; else the town of its POU seat; else of its ORP seat;
  else the ORP is not built (its villages are deleted).
  village: the hall in the same obec (several: the one in the same katastrální území, else the nearest); none: a new
  village (named after the obec) is needed. In the town's own obec, a KÚ without a hall is the core.
  Praha: správní obvod -> Praha N, městská část -> village (Praha N's own MČ is the core).
"""
import csv, json, math, re, sys
from collections import defaultdict, Counter
import numpy as np
from scipy.spatial import Delaunay
from scipy import ndimage
import shapely
from shapely.geometry import shape, Point

import os
W = sys.argv[1] if len(sys.argv) > 1 else 'wd'          # the work dir: buildings.tsv and game.json
OUT = sys.argv[2] if len(sys.argv) > 2 else 'out'
_REPOS = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
RAW = os.environ.get('RUIAN_RAW', os.path.join(_REPOS, 'administrative-maps', 'build', 'raw')) + '/'
EXTRA = os.environ.get('BORDERS_EXTRA', os.path.join(W, 'ruian')) + '/'   # fetch.py's layers and anchors.json
PRAHA = 554782
ALIASES = {'Brandýs nad Labem - Stará Boleslav': 'Brandýs nad Labem-Stará Boleslav'}

def strip(n):
	m = re.match(r'^(.*) \[[^\]]*\]$', n)
	return m.group(1) if m else n

def load(p):
	return json.load(open(p, encoding='utf-8'))

game = load(f'{W}/game.json')
obce_f = load(RAW + 'obce.geojson')['features']
casti_f = load(RAW + 'casti-obci.geojson')['features']
orp_f = load(RAW + 'orp.geojson')['features']
okres_n = {f['properties']['kod']: f['properties']['nazev'] for f in load(RAW + 'okresy.geojson')['features']}
pou_p = {f['properties']['kod']: f['properties'] for f in load(EXTRA + 'pou.geojson')['features']}
so_f = load(EXTRA + 'praha-so.geojson')['features']
momc_f = load(EXTRA + 'momc.geojson')['features']
ku_f = load(EXTRA + 'ku.geojson')['features']

obec = {}
for f in obce_f:
	p = f['properties']
	obec[p['kod']] = dict(kod=p['kod'], name=p['nazev'], okres=p['okres'], pou=p['pou'], geom=shape(f['geometry']).buffer(0))
orp = {f['properties']['kod']: dict(name=f['properties']['nazev'], seat=f['properties']['spravniobeckod']) for f in orp_f}
for o in obec.values():
	pp = pou_p.get(o['pou'])
	o['pou_seat'] = pp['spravniobeckod'] if pp else None
	o['orp'] = pp['orp'] if pp else None
	o['orp_seat'] = orp[o['orp']]['seat'] if o['orp'] in orp else None
	o['orp_name'] = orp[o['orp']]['name'] if o['orp'] in orp else '?'
	o['pou_name'] = pp['nazev'] if pp else '?'

ob_kods = list(obec)
ob_geoms = [obec[k]['geom'] for k in ob_kods]
ob_tree = shapely.STRtree(ob_geoms)
ku = [dict(kod=f['properties']['kod'], name=f['properties']['nazev'], obec=f['properties']['obec'], geom=shape(f['geometry']).buffer(0)) for f in ku_f]
ku_tree = shapely.STRtree([k['geom'] for k in ku])
so = [dict(name=f['properties']['nazev'], kod=f['properties']['kod'], geom=shape(f['geometry']).buffer(0)) for f in so_f]
momc = [dict(name=f['properties']['nazev'], kod=f['properties']['kod'], so=f['properties']['spravniobvod'], obec=f['properties']['obec'], geom=shape(f['geometry']).buffer(0)) for f in momc_f]
momc_obce = set(m['obec'] for m in momc)
so_by_kod = {s['kod']: s for s in so}

def locate(tree, geoms, pts):
	"""index of the polygon containing each point; nearest polygon for points in none (-1 only if empty)"""
	P = shapely.points(pts)
	res = np.full(len(pts), -1)
	a, b = tree.query(P, predicate='within')
	res[a] = b
	miss = np.where(res < 0)[0]
	if len(miss):
		a2, b2 = tree.query_nearest(P[miss], return_distance=False)
		res[miss[a2]] = b2
	return res

# real places: parts of municipalities (definiční body) first, then municipality centroids
places = defaultdict(list)   # name -> [(x, y, obec kod)]
for f in casti_f:
	g = f.get('geometry')
	if g and g['type'] == 'Point':
		places[f['properties']['nazev']].append((g['coordinates'][0], g['coordinates'][1], f['properties']['obec']))
for o in obec.values():
	if not any(p[2] == o['kod'] for p in places.get(o['name'], [])):
		c = o['geom'].representative_point()
		places[o['name']].append((c.x, c.y, o['kod']))
for m in momc:
	c = m['geom'].representative_point()
	places[m['name']].append((c.x, c.y, m['obec']))
	on = obec[m['obec']]['name']
	if not m['name'].startswith(on):      # Ostrava's parts are named without the city ("Plesná"); the owner writes "Ostrava - Plesná"
		places[f"{on}-{m['name']}"].append((c.x, c.y, m['obec']))
import unicodedata
def unacc(n):
	return ''.join(ch for ch in unicodedata.normalize('NFD', n.lower()) if unicodedata.category(ch) != 'Mn')
def norm(n):
	return n.replace(' - ', '-').strip()
by_unacc = defaultdict(list)
for n, pl in places.items():
	for p in pl: by_unacc[unacc(n)].append((p, n))
all_pts = [(p, n) for n, pl in places.items() for p in pl]
AP = np.array([[p[0], p[1]] for p, n in all_pts])
def lev(a, b):
	if abs(len(a) - len(b)) > 2: return 9
	prev = list(range(len(b) + 1))
	for i, ca in enumerate(a, 1):
		cur = [i]
		for j, cb in enumerate(b, 1):
			cur.append(min(prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (ca != cb)))
		prev = cur
	return prev[-1]
def match_place(name, ex, ey, km=15):
	n = norm(name)
	cand = [(p, n) for p in places.get(n, [])]
	kind = 'exact'
	near = lambda c: [x for x in c if math.hypot(x[0][0] - ex, x[0][1] - ey) <= km * 1000]
	if not near(cand):
		cand = by_unacc.get(unacc(n), []); kind = 'accents'
	if not near(cand):
		d = np.hypot(AP[:, 0] - ex, AP[:, 1] - ey)
		u = unacc(n)
		cand = [all_pts[i] for i in np.where(d <= km * 1000)[0] if lev(u, unacc(all_pts[i][1])) <= 2]; kind = 'typo'
	cand = near(cand) or cand
	if not cand: return None
	b = min(cand, key=lambda x: (x[0][0] - ex) ** 2 + (x[0][1] - ey) ** 2)
	return b[0], b[1], kind

cities = game['cities']
for i, c in enumerate(cities):
	c['idx'] = i
	c['plain'] = strip(c['name'])

# --- control points: towns with one namesake obec and village halls by name -------------------------------------
pairs = []
for c in cities:
	n = ALIASES.get(c['plain'], c['plain'])
	cand = [o for o in obec.values() if o['name'] == n]
	if len(cand) == 1:
		pl = [p for p in places.get(n, []) if p[2] == cand[0]['kod']]
		x, y = (pl[0][0], pl[0][1]) if pl else (cand[0]['geom'].centroid.x, cand[0]['geom'].centroid.y)
		pairs.append(('town', c['name'], c['pos']['x'], c['pos']['y'], x, y))
G = np.array([[p[2], p[3], 1.0] for p in pairs]); X = np.array([[p[4], p[5]] for p in pairs])
aff_gr = np.linalg.lstsq(G, X, rcond=None)[0]
def aff(gx, gy):
	return np.array([gx, gy, 1.0]) @ aff_gr

halls = []   # every village hall
for c in cities:
	for v in c['villages']:
		halls.append(dict(town=c['idx'], id=v['id'], name=v['name'], plain=strip(v['name']), x=v['hall']['x'], y=v['hall']['y'], n=v['buildings']))
for h in halls:
	ex, ey = aff(h['x'], h['y'])
	m = match_place(h['plain'], ex, ey)
	if m:
		b, h['match_name'], h['match_kind'] = m
		h['match_km'] = math.hypot(b[0] - ex, b[1] - ey) / 1000
		h['real'] = (b[0], b[1]); h['match_obec'] = b[2]
		if h['match_km'] <= 15:
			pairs.append(('village', h['name'], h['x'], h['y'], b[0], b[1]))
	else:
		h['match_km'] = None
# the owner's calibration anchors (simutrans-map tools/corridor/anchors.json: stops matched to real stops, motorway exits)
if '--no-anchors' not in sys.argv:
	from pyproj import Transformer
	tr = Transformer.from_crs('EPSG:4326', 'EPSG:5514', always_xy=True)
	KX = 111.32 * math.cos(math.radians(49.55)); KY = 111.13
	A = load(EXTRA + 'anchors.json')
	lon = [15.15 + a['e'] / KX for a in A]; lat = [49.55 + a['n'] / KY for a in A]
	ax, ay = tr.transform(lon, lat)
	for a, x, y in zip(A, ax, ay):
		pairs.append(('anchor', a['nm'], a['x'], a['y'], x, y))
seen = {}
for p in pairs:
	seen.setdefault((round(p[4]), round(p[5])), p)
pairs = list(seen.values())
G = np.array([[p[2], p[3]] for p in pairs], float); X = np.array([[p[4], p[5]] for p in pairs], float)
aff_rg = np.linalg.lstsq(np.c_[X, np.ones(len(X))], G, rcond=None)[0]
lo, hi = X.min(axis=0) - 80000, X.max(axis=0) + 80000
frame = np.array([(lo[0] + (hi[0] - lo[0]) * t, y) for t in np.linspace(0, 1, 9) for y in (lo[1], hi[1])] +
	[(x, lo[1] + (hi[1] - lo[1]) * t) for t in np.linspace(0, 1, 9)[1:-1] for x in (lo[0], hi[0])])
n_control = len(X)
X = np.r_[X, frame]; G = np.r_[G, np.c_[frame, np.ones(len(frame))] @ aff_rg]
dropped = []
while True:
	tri = Delaunay(G); v = tri.simplices
	def area(P):
		a, b, c = P[v[:, 0]], P[v[:, 1]], P[v[:, 2]]
		return (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0])
	ar, ag = area(X), area(G)
	orient = np.sign(np.median(np.sign(ar * ag)))
	bad = np.sign(ar * ag) != orient
	if not bad.any(): break
	counts = np.bincount(v[bad].ravel(), minlength=len(X)); counts[n_control:] = 0
	w = int(np.argmax(counts))
	if counts[w] == 0: break
	dropped.append(pairs[w]); X = np.delete(X, w, 0); G = np.delete(G, w, 0); del pairs[w]; n_control -= 1
dropped_names = set((p[2], p[3]) for p in dropped)

def warp(src_tri, S, D, pts, aff_m):
	pts = np.asarray(pts, float)
	out = np.c_[pts, np.ones(len(pts))] @ aff_m
	s = src_tri.find_simplex(pts); inside = s >= 0
	if inside.any():
		T = src_tri.transform[s[inside]]
		b = np.einsum('ijk,ik->ij', T[:, :2, :], pts[inside] - T[:, 2, :])
		bc = np.c_[b, 1 - b.sum(axis=1)]
		out[inside] = np.einsum('ij,ijk->ik', bc, D[src_tri.simplices[s[inside]]])
	return out
to_real = lambda pts: warp(tri, G, X, pts, aff_gr)
tri_r = Delaunay(X)
to_game = lambda pts: warp(tri_r, X, G, pts, aff_rg)

# leave-one-out error (tiles) per control point, to say how sure a border is
loo = []
for i in range(0, n_control, max(1, n_control // 3000)):
	m = np.ones(len(X), bool); m[i] = False
	t2 = Delaunay(G[m]); s = t2.find_simplex(G[i])
	if s < 0: continue
	T = t2.transform[s]; b = T[:2] @ (G[i] - T[2]); bc = np.r_[b, 1 - b.sum()]
	r = bc @ X[m][t2.simplices[s]]
	g_back = to_game([r])[0]
	loo.append((G[i][0], G[i][1], math.hypot(*(r - X[i])) / 77.0))
loo = np.array(loo)
print(f'control points {n_control} ({Counter(p[0] for p in pairs)}), dropped {len(dropped)} ({Counter(p[0] for p in dropped)}), leave-one-out median {np.median(loo[:,2]):.1f} tiles, p90 {np.percentile(loo[:,2],90):.1f}', file=sys.stderr)
tile_m = np.median([math.hypot(*(to_real([[x + 1, y]])[0] - to_real([[x, y]])[0])) for x, y in G[:200]])

# --- towns -> obec ---------------------------------------------------------------------------------------------------
town_obec = {}
for c in cities:
	if c['plain'].startswith('Praha '):
		town_obec[c['idx']] = PRAHA
		continue
	n = ALIASES.get(c['plain'], c['plain'])
	cand = [o for o in obec.values() if o['name'] == n]
	r = to_real([[c['pos']['x'], c['pos']['y']]])[0]
	if cand:
		best = min(cand, key=lambda o: o['geom'].distance(Point(*r)))
		town_obec[c['idx']] = best['kod']
		c['obec_dist_km'] = best['geom'].distance(Point(*r)) / 1000
	else:
		town_obec[c['idx']] = None
		print('town without obec:', c['name'], file=sys.stderr)
obec_town = defaultdict(list)
for t, k in town_obec.items():
	if k: obec_town[k].append(t)
praha_town = {c['plain']: c['idx'] for c in cities if c['plain'].startswith('Praha ')}

def target_town_of_obec(k):
	o = obec[k]
	if obec_town.get(k): return obec_town[k][0], 'own'
	if o['pou_seat'] in obec_town: return obec_town[o['pou_seat']][0], 'POU'
	if o['orp_seat'] in obec_town: return obec_town[o['orp_seat']][0], 'ORP'
	return None, 'unbuilt'

# --- halls: their real obec, KÚ ------------------------------------------------------------------------------------
H = np.array([[h['x'], h['y']] for h in halls], float)
Hr = to_real(H)
h_ob = locate(ob_tree, ob_geoms, Hr)
h_ku = locate(ku_tree, [k['geom'] for k in ku], Hr)
for i, h in enumerate(halls):
	h['real_w'] = Hr[i]
	h['obec_pos'] = ob_kods[h_ob[i]]          # obec where the warp puts the hall tile
	h['obec'] = h.get('match_obec') if h.get('match_km') is not None and h['match_km'] <= 15 else h['obec_pos']
	h['ku'] = h_ku[i]
	if h['obec'] in momc_obce:
		mn = h.get('match_name', norm(h['plain'])); on = obec[h['obec']]['name']
		mi = [j for j, m in enumerate(momc) if m['obec'] == h['obec'] and (m['name'] == mn or f"{on}-{m['name']}" == mn)]
		h['momc'] = mi[0] if mi else None
hall_by_obec = defaultdict(list)
for i, h in enumerate(halls):
	hall_by_obec[h['obec']].append(i)
hall_by_ku = defaultdict(list)
for i, h in enumerate(halls):
	hall_by_ku[ku[h['ku']]['kod']].append(i)
hall_by_momc = defaultdict(list)
for i, h in enumerate(halls):
	if h.get('momc') is not None: hall_by_momc[h['momc']].append(i)

# --- buildings -------------------------------------------------------------------------------------------------------
rows = list(csv.DictReader(open(f'{W}/buildings.tsv', encoding='utf-8', errors='replace'), delimiter='\t'))
name_idx = {}
for c in cities:
	name_idx.setdefault((c['pos']['x'], c['pos']['y']), c['idx'])
B = []   # one per building (its first tile), with its tiles
by_first = defaultdict(list)
for r in rows:
	by_first[(int(r['first_x']), int(r['first_y']))].append(r)
for (fx, fy), rs in by_first.items():
	r = rs[0]
	B.append(dict(x=fx, y=fy, town=name_idx[(int(r['town_x']), int(r['town_y']))], village=int(r['village']), hall=int(r['hall']),
		tiles=[(int(t['x']), int(t['y'])) for t in rs], level=int(r['level']), desc=r['desc']))
P = np.array([[b['x'], b['y']] for b in B], float)
Pr = to_real(P)
b_ob = locate(ob_tree, ob_geoms, Pr)
b_ku = locate(ku_tree, [k['geom'] for k in ku], Pr)
so_tree = shapely.STRtree([s['geom'] for s in so]); mo_tree = shapely.STRtree([m['geom'] for m in momc])
b_so = locate(so_tree, [s['geom'] for s in so], Pr)
b_mo = locate(mo_tree, [m['geom'] for m in momc], Pr)
# distance to the obec border in tiles (how sure the side is)
bd = shapely.distance(shapely.boundary(np.array(ob_geoms, dtype=object)[b_ob]), shapely.points(Pr)) / tile_m
hall_xy = {(h['x'], h['y']): i for i, h in enumerate(halls)}
village_name = {}
for c in cities:
	village_name[(c['idx'], 0)] = '(core)'
	for v in c['villages']:
		village_name[(c['idx'], v['id'])] = v['name']
hall_index = {(h['town'], h['id']): i for i, h in enumerate(halls)}

new_villages = defaultdict(list)    # key -> building indices
def nearest(hs, b):
	return min(hs, key=lambda h: (halls[h]['x'] - b['x']) ** 2 + (halls[h]['y'] - b['y']) ** 2)
town_momc = {}
for c in cities:
	if town_obec.get(c['idx']) in momc_obce:
		town_momc[c['idx']] = locate(mo_tree, [m['geom'] for m in momc], to_real([[c['pos']['x'], c['pos']['y']]]))[0]
for i, b in enumerate(B):
	k = ob_kods[b_ob[i]]; b['obec'] = k; b['border'] = float(bd[i])
	b['cur'] = (b['town'], b['village'])
	if b['hall']:
		hi = hall_xy.get((b['x'], b['y']))
		b['tgt'] = None   # halls are decided with their village
		continue
	if k == PRAHA:
		m = momc[b_mo[i]]; s = so_by_kod.get(m['so']) or so[b_so[i]]
		t = praha_town.get(s['name'])
		if t is None:
			b['tgt'] = None; b['why'] = 'praha-unbuilt'; continue
		if m['name'] == s['name'] or m['name'] == s['name'].replace(' ', ' '):
			b['tgt'] = (t, 'core'); b['why'] = 'praha-core'
		else:
			hs = hall_by_momc.get(b_mo[i], [])
			if hs: b['tgt'] = (t, ('hall', nearest(hs, b))); b['why'] = 'praha-mc'
			else: b['tgt'] = (t, ('new', 'momc', b_mo[i])); b['why'] = 'praha-new'; new_villages[('momc', b_mo[i])].append(i)
		continue
	t, why = target_town_of_obec(k)
	b['why'] = why
	if t is None:
		b['tgt'] = None; continue
	if k in momc_obce and why == 'own' and momc[b_mo[i]]['obec'] == k:
		hs = hall_by_momc.get(b_mo[i], [])
		if hs: b['tgt'] = (t, ('hall', nearest(hs, b))); b['why'] = 'mc'
		elif town_momc.get(t) == b_mo[i]: b['tgt'] = (t, 'core'); b['why'] = 'mc-core'
		else: b['tgt'] = (t, ('new', 'momc', b_mo[i])); b['why'] = 'mc-new'; new_villages[('momc', b_mo[i])].append(i)
		continue
	hs = hall_by_obec.get(k, [])
	kk = ku[b_ku[i]]['kod']
	if why == 'own':
		hk = [h for h in hall_by_ku.get(kk, []) if halls[h]['obec'] == k]
		b['tgt'] = (t, ('hall', nearest(hk, b))) if hk else (t, 'core')
	elif hs:
		if len(hs) == 1: b['tgt'] = (t, ('hall', hs[0]))
		else:
			hk = [h for h in hs if ku[halls[h]['ku']]['kod'] == kk]
			if hk: b['tgt'] = (t, ('hall', nearest(hk, b)))
			else:
				d = [(halls[h]['x'] - b['x']) ** 2 + (halls[h]['y'] - b['y']) ** 2 for h in hs]
				b['tgt'] = (t, ('hall', hs[int(np.argmin(d))]))
	else:
		b['tgt'] = (t, ('new', 'obec', k)); new_villages[('obec', k)].append(i)

def tgt_key(b):
	if b['tgt'] is None: return None
	t, v = b['tgt']
	if v == 'core': return (t, 'core')
	if v[0] == 'hall': return (t, 'hall', v[1])
	return (t, 'new', v[1], v[2])
def cur_key(b):
	t, v = b['cur']
	if v == 0: return (t, 'core')
	return (t, 'hall', hall_index.get((t, v)))

# --- villages (halls): where each goes --------------------------------------------------------------------------------
for i, h in enumerate(halls):
	k = h['obec']
	h['obec_name'] = obec[k]['name'] if k in obec else '?'
	h['orp_name'] = obec[k]['orp_name'] if k in obec else '?'
	h['pou_name'] = obec[k]['pou_name'] if k in obec else '?'
	h['okres'] = okres_n.get(obec[k]['okres'], '?') if k in obec else '?'
	if k == PRAHA:
		if h.get('momc') is not None:
			s = so_by_kod.get(momc[h['momc']]['so'])
			t = praha_town.get(s['name']) if s else None
			h['tgt_town'] = t; h['why'] = 'praha-mc'
		else:
			s = so[locate(so_tree, [x['geom'] for x in so], [h['real_w']])[0]]
			h['tgt_town'] = praha_town.get(s['name']); h['why'] = 'praha'
	else:
		t, why = target_town_of_obec(k)
		h['tgt_town'] = t; h['why'] = why
	h['warp_obec_differs'] = h['obec_pos'] != h['obec']
	if h.get('real') is not None:
		g = to_game([h['real']])[0]
		h['real_game'] = (float(g[0]), float(g[1])); h['off_tiles'] = math.hypot(g[0] - h['x'], g[1] - h['y'])

praha_hall_so = {}
for c in cities:
	if c['plain'].startswith('Praha '):
		r = to_real([[c['pos']['x'], c['pos']['y']]])
		praha_hall_so[c['plain']] = so[locate(so_tree, [x['geom'] for x in so], r)[0]]['name']
print('Praha town halls in SO:', {k: v for k, v in praha_hall_so.items() if k != v}, file=sys.stderr)
json.dump(dict(praha_hall_so=praha_hall_so, dropped=[(p[1], p[2], p[3]) for p in dropped]), open(f'{OUT}/dropped.json', 'w'), ensure_ascii=False)
np.save(f'{OUT}/loo.npy', loo)
import pickle
pickle.dump(dict(B=B, halls=halls, cities=[dict(idx=c['idx'], name=c['name'], plain=c['plain'], pos=c['pos'], limits_nw=c['limits_nw'], limits_se=c['limits_se'], population=c['population'], obec=town_obec.get(c['idx']), obec_dist_km=c.get('obec_dist_km')) for c in cities],
	obec={k: {kk: vv for kk, vv in o.items() if kk != 'geom'} for k, o in obec.items()}, momc=[{k: v for k, v in m.items() if k != 'geom'} for m in momc],
	new_villages=dict(new_villages), tile_m=tile_m, village_name=village_name, hall_index=hall_index), open(f'{OUT}/result.pkl', 'wb'))
# border lines in game coordinates for the pictures (obce, KÚ not drawn)
lines = []
for k in ob_kods:
	g = obec[k]['geom'].simplify(30)
	for poly in getattr(g, 'geoms', [g]):
		c = np.asarray(poly.exterior.coords)
		lines.append((k, to_game(c)))
pickle.dump(lines, open(f'{OUT}/obec_lines.pkl', 'wb'))
plines = []
for m in momc:
	g = m['geom'].simplify(20)
	for poly in getattr(g, 'geoms', [g]):
		plines.append((m['name'], to_game(np.asarray(poly.exterior.coords))))
pickle.dump(plines, open(f'{OUT}/momc_lines.pkl', 'wb'))
print('done', len(B), 'buildings', len(halls), 'halls', file=sys.stderr)
