"""Compares a buildingdump of the converted save with the plan's expected state (OUT/expected.pkl).

Usage: python3 tools/borders/check.py OUT buildings-after.tsv"""
import csv, pickle, sys
from collections import Counter
OUT, DUMP = sys.argv[1], sys.argv[2]
exp = pickle.load(open(f'{OUT}/expected.pkl', 'rb'))
got = {}
for r in csv.DictReader(open(DUMP, encoding='utf-8', errors='replace'), delimiter='\t'):
	if r['hall'] == '1': continue
	k = (int(r['first_x']), int(r['first_y']))
	got[k] = ((int(r['town_x']), int(r['town_y'])), 'core' if r['village'] == '0' else (int(r['village_x']), int(r['village_y'])), r['village_name'])
res = Counter(); bad = []
for k, (town, v) in exp.items():
	g = got.get(k)
	if g is None: res['missing'] += 1; continue
	if g[0] != town: res['wrong town'] += 1; bad.append((k, 'town', town, g)); continue
	if v == 'core': ok = g[1] == 'core'
	elif v[0] == 'new': ok = g[1] != 'core' and g[2].startswith(v[1])
	else: ok = g[1] == v
	res['ok' if ok else 'wrong village'] += 1
	if not ok: bad.append((k, 'village', v, g))
print(res)
for b in bad[:20]: print(b)
