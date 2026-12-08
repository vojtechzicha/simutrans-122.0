# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "scipy", "shapely>=2.1"]
# ///
"""The plan for the game's -borders batch mode from analyze.py's result (OUT/result.pkl).

The owner's choices of 8 Dec 2026 (documentation/fork-features/villages.md, "Real borders"):
- villages whose obec has neither its POU seat nor its ORP seat on the map are deleted (their houses go to the core
  of their town), except a hall whose obec is itself a POU seat (Adamov);
- a village goes to the town of its POU seat, else of its ORP seat (move);
- east of the owner's anchors (Moravia, x > MORAVIA_X) the fit is too loose for single houses: only whole villages
  move there, no house is reassigned by position and no new village is made;
- a piece of a settlement of 5 houses or fewer, all within 4 tiles of the border, follows the rest of it;
- no new village below 5 houses: those houses go to the nearest village of their town;
- hall names that matched their real place only through a typo or an accent get the real spelling (code kept).

Usage: uv run tools/borders/plan.py OUT  -> OUT/plan.tsv and OUT/plan-summary.txt
"""
import pickle, re, sys, math
from collections import Counter, defaultdict
import numpy as np
from scipy import ndimage

OUT = sys.argv[1] if len(sys.argv) > 1 else 'out'
MORAVIA_X = 4266
SLIVER_HOUSES, SLIVER_TILES, MIN_NEW = 5, 4, 5

D = pickle.load(open(f'{OUT}/result.pkl', 'rb'))
B, halls, cities, obec, momc = D['B'], D['halls'], D['cities'], D['obec'], D['momc']
city = {c['idx']: c for c in cities}
hall_index = D['hall_index']
tpos = lambda t: (city[t]['pos']['x'], city[t]['pos']['y'])

def code_of(name):
	m = re.match(r'^.* (\[[^\]]*\])$', name)
	return m.group(1) if m else None

# --- halls -------------------------------------------------------------------------------------------------------------
ops = []
hall_town = {}      # hall index -> its town after the plan (None: deleted)
deleted, moved, renamed, kept_seat = [], [], [], []
for i, h in enumerate(halls):
	o = obec.get(h['obec'], {})
	if h['tgt_town'] is None:
		if o.get('kod') is not None and o.get('kod') == o.get('pou_seat'):
			hall_town[i] = h['town']; kept_seat.append(h['name'])        # a POU seat itself: stays as it is
		else:
			hall_town[i] = None; deleted.append(i)
			ops.append(f"delete\t{h['x']}\t{h['y']}")
		continue
	hall_town[i] = h['tgt_town']
	if h['tgt_town'] != h['town']:
		moved.append(i)
		tx, ty = tpos(h['tgt_town'])
		ops.append(f"move\t{h['x']}\t{h['y']}\t{tx}\t{ty}")
	if h.get('match_kind') in ('typo', 'accents'):
		c = code_of(h['name'])
		new = h['match_name'] + (' ' + c if c else '')
		if new != h['name']:
			renamed.append((h['name'], new))
			ops.append(f"rename\t{h['x']}\t{h['y']}\t{new}")

# --- houses: what each should be -----------------------------------------------------------------------------------------
# town halls stay in the core of their town
houses = [b for b in B if not b['hall'] and (city[b['town']]['pos']['x'], city[b['town']]['pos']['y']) not in b['tiles']]
def cur_id(b):
	t, v = b['cur']
	return (t, 'core') if v == 0 else (t, 'hall', hall_index[(t, v)])
def after_ops(b):
	"""where the house stands after the hall operations alone"""
	c = cur_id(b)
	if c[1] == 'core': return c
	nt = hall_town[c[2]]
	return None if nt is None else (nt, 'hall', c[2])
def wanted(b):
	"""(town, 'core') | (town, 'hall', i) | (town, 'new', kind, k)"""
	a = after_ops(b)
	keep = a if a is not None else (b['cur'][0], 'core')
	if b['x'] > MORAVIA_X or b['tgt'] is None:
		return keep
	t, v = b['tgt']
	if v == 'core': w = (t, 'core')
	elif v[0] == 'hall': w = (t, 'hall', v[1])
	else: w = (t, 'new', v[1], int(v[2]))
	if w[1] == 'hall' and hall_town.get(w[2]) != t:
		return keep      # its hall does not end in that town (deleted, or kept as a seat)
	return w
for b in houses:
	b['want'] = wanted(b)

# slivers: settlements (houses with roads between them) in Bohemia
bo = [b for b in houses if b['x'] <= MORAVIA_X]
xs = np.array([b['x'] for b in bo]); ys = np.array([b['y'] for b in bo])
x0, y0 = xs.min(), ys.min()
grid = np.zeros((ys.max() - y0 + 1, xs.max() - x0 + 1), bool)
grid[ys - y0, xs - x0] = True
lab, _ = ndimage.label(ndimage.binary_dilation(grid, iterations=2), structure=np.ones((3, 3)))
groups = defaultdict(list)
for b, g in zip(bo, lab[ys - y0, xs - x0]):
	groups[g].append(b)
sliver_n = 0
for g, bs in groups.items():
	tw = Counter(b['want'][0] for b in bs)
	if len(tw) < 2: continue
	main = tw.most_common(1)[0][0]
	mains = [b for b in bs if b['want'][0] == main]
	for t in tw:
		if t == main: continue
		piece = [b for b in bs if b['want'][0] == t]
		if len(piece) <= SLIVER_HOUSES and all(b['border'] < SLIVER_TILES for b in piece):
			for b in piece:
				n = min(mains, key=lambda m: (m['x'] - b['x']) ** 2 + (m['y'] - b['y']) ** 2)
				b['want'] = n['want']; sliver_n += 1

# new villages: at least MIN_NEW houses, else the nearest village of the town
newv = defaultdict(list)
for b in houses:
	if b['want'][1] == 'new': newv[b['want']].append(b)
kept_new = {k: v for k, v in newv.items() if len(v) >= MIN_NEW}
spot = {}
for k, bs in kept_new.items():
	mx, my = np.mean([b['x'] for b in bs]), np.mean([b['y'] for b in bs])
	c = min(bs, key=lambda b: (b['x'] - mx) ** 2 + (b['y'] - my) ** 2)
	spot[k] = (c['x'], c['y'])
def villages_of(t):
	out = [((tpos(t)), (t, 'core'))]
	out += [((halls[i]['x'], halls[i]['y']), (t, 'hall', i)) for i, nt in hall_town.items() if nt == t]
	out += [(spot[k], k) for k in kept_new if k[0] == t]
	return out
tiny_n = 0
for k, bs in newv.items():
	if k in kept_new: continue
	vs = villages_of(k[0])
	for b in bs:
		b['want'] = min(vs, key=lambda v: (v[0][0] - b['x']) ** 2 + (v[0][1] - b['y']) ** 2)[1]; tiny_n += 1

def vname(k):
	return obec[k[3]]['name'] if k[2] == 'obec' else momc[k[3]]['name']
keys = {}
for k in sorted(kept_new, key=lambda k: (city[k[0]]['plain'], vname(k))):
	key = f"{k[2]}{k[3]}"
	keys[k] = key
	tx, ty = tpos(k[0])
	ops.append(f"new\t{key}\t{spot[k][0]}\t{spot[k][1]}\t{tx}\t{ty}\t{vname(k)}")

# house lines: only where the hall operations alone do not already give the wanted place
n_house = 0
for b in houses:
	w = b['want']
	if w == after_ops(b): continue
	tx, ty = tpos(w[0])
	ref = 'core' if w[1] == 'core' else (f"h:{halls[w[2]]['x']},{halls[w[2]]['y']}" if w[1] == 'hall' else f"n:{keys[w]}")
	ops.append(f"house\t{b['x']}\t{b['y']}\t{tx}\t{ty}\t{ref}")
	n_house += 1

with open(f'{OUT}/plan.tsv', 'w', encoding='utf-8') as f:
	f.write('# tools/borders/plan.py: towns and villages by the real borders\n')
	for o in ops: f.write(o + '\n')
# the expected state, for check.py
exp = {}
for b in houses:
	w = b['want']
	exp[(b['x'], b['y'])] = (tpos(w[0]), 'core' if w[1] == 'core' else ((halls[w[2]]['x'], halls[w[2]]['y']) if w[1] == 'hall' else ('new', vname(w))))
pickle.dump(exp, open(f'{OUT}/expected.pkl', 'wb'))
st = Counter('town' if b['want'][0] != b['cur'][0] else ('village' if b['want'] != cur_id(b) else 'same') for b in houses)
summary = (f"halls: {len(deleted)} deleted, {len(moved)} moved, {len(renamed)} renamed, kept as POU seats: {', '.join(kept_seat) or '-'}\n"
	f"new villages: {len(kept_new)} ({sum(len(v) for v in kept_new.values())} houses); {len(newv) - len(kept_new)} too small ({tiny_n} houses to the nearest village)\n"
	f"slivers that follow their settlement: {sliver_n} houses\n"
	f"houses: {st['town']} change town, {st['village']} change village, {st['same']} stay; {n_house} house lines\n")
open(f'{OUT}/plan-summary.txt', 'w').write(summary)
print(summary, end='')
