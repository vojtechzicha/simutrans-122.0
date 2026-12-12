# variants under the game's real max_hops cap
import os; EXPORT = os.environ.get("EXPORT", "export.json")
import random, sys, json, time
from net import Net
from search import search, truth, legs
from variants import split_composites, replace_shuttles, auto_links, shuttles
exp, seed, n, R = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
random.seed(seed)
M = Net(EXPORT); M.build()
pos = {h: M.stops[h]['tiles'][0] for h in M.stops}
served = [h for h in M.conns if M.conns[h]]
def near(a, r):
    pa = pos[a]; return [h for h in served if abs(pos[h][0]-pa[0]) + abs(pos[h][1]-pa[1]) <= r and h != a]
V = {}
if exp == 'split':
    S = Net(EXPORT); w, parts = split_composites(S); S.build()
    origins = [h for h in parts if h in M.conns and M.conns[h]]
    V['split'] = (S, w, parts)
elif exp == 'shuttle':
    sh_halts = set()
    for s in shuttles(M):
        for p, t, hid in s['entries']:
            if M.tile.get(p) is not None: sh_halts.add(M.tile[p])
    origins = [h for h in sh_halts if h in M.conns and M.conns[h]]
    for c in (0, 4, 8):
        S = Net(EXPORT); w = replace_shuttles(S, cost=c); S.build()
        V[f'links{c}'] = (S, w, {})
elif exp == 'auto':
    origins = served
    for r in (2, 3, 4, 6):
        w = auto_links(M, r)
        V[f'auto{r}'] = (M, w, {})
res = []
t0 = time.time()
for i in range(n):
    a = random.choice(origins); cand = near(a, R)
    if not cand: continue
    b = random.choice(cand)
    r = dict(a=a, b=b)
    for cap in (2000, 10**9):
        x = search(M, [a], [b], mode='stock', max_hops=cap)
        r[f'base_{cap}'] = x['w']; r[f'base_{cap}_l'] = legs(x); r[f'base_{cap}_hops'] = x['hops']; r[f'base_{cap}_pops'] = x['pops']
    r['base_truth'] = truth(M, [a], [b])
    for k, (S, w, parts) in V.items():
        pa = random.choice(parts.get(a, [a])) if parts else a
        pb = random.choice(parts.get(b, [b])) if parts else b
        for cap in (2000, 8000, 10**9):
            x = search(S, [pa], [pb], walks=w, mode='design', max_hops=cap, exact=True)
            r[f'{k}_{cap}'] = x['w']; r[f'{k}_{cap}_l'] = legs(x); r[f'{k}_{cap}_hops'] = x['hops']; r[f'{k}_{cap}_pops'] = x['pops']
            if x['path'] and x.get('data'):
                r[f'{k}_{cap}_walks'] = sum(1 for y in x['path'][1:] if x['data'][y]['walked'])
    res.append(r)
json.dump(res, open(f'e4_{exp}_{seed}_{R}.json', 'w'))
print(exp, seed, R, len(res), time.time() - t0)
