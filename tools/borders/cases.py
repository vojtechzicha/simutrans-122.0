# /// script
# dependencies = ["numpy", "shapely>=2.1", "pillow", "scipy"]
# ///
"""Numbers and pictures of the review page (cases_def.json: the areas): OUT/cases.json, OUT/img/*.png

Usage: uv run cases.py OUT"""
import pickle, json, math, colorsys, os, sys
OUT = sys.argv[1] if len(sys.argv) > 1 else 'out'
from collections import Counter, defaultdict
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage

D = pickle.load(open(f'{OUT}/result.pkl', 'rb'))
B, halls, cities, obec, momc = D['B'], D['halls'], D['cities'], D['obec'], D['momc']
lines = pickle.load(open(f'{OUT}/obec_lines.pkl', 'rb'))
mlines = pickle.load(open(f'{OUT}/momc_lines.pkl', 'rb'))
hall_index = D['hall_index']
cn = {c['idx']: c['plain'] for c in cities}
os.makedirs(f'{OUT}/img', exist_ok=True)

def tk(b):
	if b['tgt'] is None: return ('none',)
	t, v = b['tgt']
	if v == 'core': return (t, 'core')
	if v[0] == 'hall': return (t, 'hall', v[1])
	return (t, 'new', v[1], v[2])
def ck(b):
	t, v = b['cur']
	return (t, 'core') if v == 0 else (t, 'hall', hall_index.get((t, v)))
for b in B:
	if b['hall']: b['tk'] = None; continue
	b['ck'] = ck(b); b['tk'] = tk(b)
	b['status'] = 'none' if b['tk'][0] == 'none' else ('town' if b['tk'][0] != b['ck'][0] else ('village' if b['tk'] != b['ck'] else 'same'))
nb = [b for b in B if not b['hall']]

def vname(key):
	if key[0] == 'none': return 'ORP not built'
	if key[1] == 'core': return cn[key[0]] + ' (core)'
	if key[1] == 'hall': return halls[key[2]]['name']
	return (obec[key[3]]['name'] if key[2] == 'obec' else momc[key[3]]['name']) + ' (new)'

# --- town level totals -----------------------------------------------------------------------------------------------
town_now = Counter(); town_after = Counter(); lv_now = Counter(); lv_after = Counter()
for b in nb:
	town_now[b['ck'][0]] += 1; lv_now[b['ck'][0]] += b['level']
	if b['tk'][0] != 'none': town_after[b['tk'][0]] += 1; lv_after[b['tk'][0]] += b['level']
for h in halls:   # a hall counts for the town it ends in
	town_now[h['town']] += 0
towns = []
for c in cities:
	i = c['idx']
	towns.append(dict(name=c['plain'], now=town_now[i], after=town_after[i], lnow=lv_now[i], lafter=lv_after[i], pop=c['population'],
		villages_now=sum(1 for h in halls if h['town'] == i), villages_after=sum(1 for h in halls if h['tgt_town'] == i) + len({b['tk'] for b in nb if b['tk'][0] == i and b['tk'][1] == 'new'})))
flows = Counter()
for b in nb:
	if b['status'] == 'town': flows[(cn[b['ck'][0]], cn[b['tk'][0]])] += 1

# --- halls -------------------------------------------------------------------------------------------------------------
after_count = Counter(b['tk'] for b in nb)
hall_rows = []
for i, h in enumerate(halls):
	keep = after_count.get((h['tgt_town'], 'hall', i), 0) if h['tgt_town'] is not None else 0
	hall_rows.append(dict(i=i, name=h['name'], town=cn[h['town']], to=cn.get(h['tgt_town']), why=h['why'], obec=h['obec_name'], pou=h['pou_name'], orp=h['orp_name'],
		okres=h['okres'], match_km=h['match_km'], off=h.get('off_tiles'), now=h['n'], after=keep, x=h['x'], y=h['y']))
unbuilt = [r for r in hall_rows if r['to'] is None]
nomatch = [r for r in hall_rows if r['match_km'] is None or r['match_km'] > 15]
far = sorted([r for r in hall_rows if r['off'] is not None and r['off'] > 12 and r['match_km'] is not None and r['match_km'] <= 15], key=lambda r: -r['off'])
emptied = [r for r in hall_rows if r['to'] is not None and r['now'] >= 5 and r['after'] == 0]
# unbuilt: what ORP and its POU, and the buildings around
unb_b = Counter(obec[b['obec']]['orp_name'] for b in nb if b['status'] == 'none')

# --- new villages ------------------------------------------------------------------------------------------------------
newv = []
for key, idx in D['new_villages'].items():
	bs = [B[i] for i in idx]
	name = obec[key[1]]['name'] if key[0] == 'obec' else momc[key[1]]['name']
	from_ = Counter(vname(b['ck']) for b in bs).most_common(2)
	x = np.mean([b['x'] for b in bs]); y = np.mean([b['y'] for b in bs])
	newv.append(dict(name=name, kind=key[0], town=cn[bs[0]['tgt'][0]], n=len(bs), x=int(x), y=int(y), border=float(np.median([b['border'] for b in bs])),
		frm=[f'{a} {n}' for a, n in from_], pou=obec[key[1]]['pou_name'] if key[0] == 'obec' else 'Praha', orp=obec[key[1]]['orp_name'] if key[0] == 'obec' else 'Praha'))
newv.sort(key=lambda r: -r['n'])

# --- settlements cut by a border ---------------------------------------------------------------------------------------
xs = np.array([b['x'] for b in nb]); ys = np.array([b['y'] for b in nb])
x0, y0 = xs.min(), ys.min()
grid = np.zeros((ys.max() - y0 + 1, xs.max() - x0 + 1), bool)
grid[ys - y0, xs - x0] = True
lab, nlab = ndimage.label(ndimage.binary_dilation(grid, iterations=2), structure=np.ones((3, 3)))
comp = lab[ys - y0, xs - x0]
groups = defaultdict(list)
for i, b in enumerate(nb):
	groups[comp[i]].append(b)
cuts = []
for g, bs in groups.items():
	if len(bs) < 8: continue
	tw = Counter(b['tk'][0] for b in bs)
	if len(tw) < 2: continue
	(main, nmain), = tw.most_common(1)
	minor = len(bs) - nmain
	if minor < 3: continue
	nowc = Counter(b['ck'][0] for b in bs)
	cuts.append(dict(n=len(bs), minor=minor, x=int(np.mean([b['x'] for b in bs])), y=int(np.mean([b['y'] for b in bs])),
		after=[f'{cn[t] if t != "none" else "not built"} {k}' for t, k in tw.most_common(4)], now=[f'{cn[t]} {k}' for t, k in nowc.most_common(3)],
		near=sum(1 for b in bs if b['tk'][0] != main and b['border'] < 4)))
cuts.sort(key=lambda r: -r['minor'])
print('settlements', len([g for g in groups.values() if len(g) >= 8]), 'cut', len(cuts), 'buildings on the minor side', sum(c['minor'] for c in cuts), file=sys.stderr)

# --- pictures ----------------------------------------------------------------------------------------------------------
def hue_of(t):
	return ((t * 0.6180339887) % 1.0)
def colour(key):
	if key is None: return (30, 30, 30)
	if key[0] == 'none': return (40, 40, 40)
	h = hue_of(key[0])
	if key[1] == 'core': l, s = 0.42, 0.75
	else:
		seed = hash(key[1:]) & 0xffff
		l = 0.58 + (seed % 7) * 0.035; s = 0.45 + (seed % 5) * 0.08
	r, g, b = colorsys.hls_to_rgb(h, l, s)
	return (int(r * 255), int(g * 255), int(b * 255))
try:
	FONT = ImageFont.truetype('/System/Library/Fonts/Supplemental/Arial.ttf', 13)
	FONTB = ImageFont.truetype('/System/Library/Fonts/Supplemental/Arial Bold.ttf', 15)
except Exception:
	FONT = FONTB = ImageFont.load_default()
grid_b = {}
for b in nb:
	for t in b['tiles']: grid_b[t] = b
STATUS_COL = {'same': (205, 203, 195), 'village': (240, 160, 30), 'town': (215, 35, 45), 'none': (20, 20, 20)}
def render(name, bx0, by0, bx1, by1, px, which, labels=True, praha=False):
	W, H = int((bx1 - bx0) * px), int((by1 - by0) * px)
	im = Image.new('RGB', (W, H), (238, 236, 228)); d = ImageDraw.Draw(im)
	for (x, y), b in grid_b.items():
		if bx0 <= x < bx1 and by0 <= y < by1:
			key = b['ck'] if which == 'now' else b['tk']
			c = colour(key) if which != 'changes' else STATUS_COL[b['status']]
			X, Y = (x - bx0) * px, (y - by0) * px
			d.rectangle([X, Y, X + px - 1, Y + px - 1], fill=c)
			if which == 'after' and key[0] == 'none' and False:
				d.line([X, Y, X + px - 1, Y + px - 1], fill=(220, 40, 40))
	for k, pts in lines:
		if pts[:, 0].max() < bx0 or pts[:, 0].min() > bx1 or pts[:, 1].max() < by0 or pts[:, 1].min() > by1: continue
		d.line([((x - bx0 + .5) * px, (y - by0 + .5) * px) for x, y in pts], fill=(20, 20, 20), width=max(1, px // 3))
	if praha:
		for k, pts in mlines:
			d.line([((x - bx0 + .5) * px, (y - by0 + .5) * px) for x, y in pts], fill=(90, 90, 90), width=1)
	lab = []
	if labels:
		for c in cities:
			x, y = c['pos']['x'], c['pos']['y']
			if bx0 <= x < bx1 and by0 <= y < by1:
				lab.append(((x - bx0) * px, (y - by0) * px, c['plain'], True, None))
		for i, h in enumerate(halls):
			if bx0 <= h['x'] < bx1 and by0 <= h['y'] < by1:
				gone = which != 'now' and h['tgt_town'] is None
				lab.append(((h['x'] - bx0) * px, (h['y'] - by0) * px, h['plain'], False, colour((h['town'] if which == 'now' else h['tgt_town'], 'hall', i)) if not gone else (40, 40, 40)))
		if which != 'now':
			for v in newv:
				if bx0 <= v['x'] < bx1 and by0 <= v['y'] < by1:
					lab.append(((v['x'] - bx0) * px, (v['y'] - by0) * px, '+ ' + v['name'].replace('Praha-', ''), False, None))
	for X, Y, t, big, col in lab:
		f = FONTB if big else FONT
		if big: d.rectangle([X - 4, Y - 4, X + 4, Y + 4], fill=(0, 0, 0))
		elif col: d.ellipse([X - 4, Y - 4, X + 4, Y + 4], fill=col, outline=(0, 0, 0))
		d.text((X + 6, Y - 8), t, font=f, fill=(0, 0, 0), stroke_width=3, stroke_fill=(255, 255, 255))
	im.save(ff'{OUT}/img/{name}-{which}.png', optimize=True)
	return W, H

CASES = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'cases_def.json')))
for c in CASES:
	for which in ('now', 'after', 'changes'):
		c['w'], c['h'] = render(c['id'], *c['box'], c['px'], which, praha=c.get('praha', False))
	bs = [b for b in nb if c['box'][0] <= b['x'] < c['box'][2] and c['box'][1] <= b['y'] < c['box'][3]]
	c['counts'] = Counter(b['status'] for b in bs)
	tw = set(b['ck'][0] for b in bs) | set(b['tk'][0] for b in bs if b['tk'][0] != 'none')
	c['legend'] = sorted([(cn[t], '#%02x%02x%02x' % colour((t, 'core'))) for t in tw])
json.dump(dict(cases=CASES, towns=towns, flows=flows.most_common(60), unbuilt=unbuilt, unbuilt_buildings=unb_b.most_common(), nomatch=nomatch, far=far[:60], far_n=len(far),
	emptied=emptied, newv=newv, cuts=cuts[:60], cuts_n=len(cuts), cuts_minor=sum(c['minor'] for c in cuts), totals=Counter(b['status'] for b in nb), n=len(nb),
	halls=Counter('unbuilt' if r['to'] is None else ('moves' if r['to'] != r['town'] else 'stays') for r in hall_rows)), open(f'{OUT}/cases.json', 'w'), ensure_ascii=False, default=lambda o: o if not isinstance(o, np.generic) else o.item())
print('ok', file=sys.stderr)
