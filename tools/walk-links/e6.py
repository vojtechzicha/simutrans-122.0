import random, sys, json, statistics as st, collections
import os; EXPORT = os.environ.get("EXPORT", "export.json")
from net import Net
from search import search, legs
from gsearch3 import gsearch, groups_of
from variants import replace_shuttles, auto_links, shuttles
exp, seed, n, R = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
random.seed(seed)
M = Net(EXPORT); M.build()
pos = {h: M.stops[h]['tiles'][0] for h in M.stops}
served = [h for h in M.conns if M.conns[h]]
def near(a, r):
    pa = pos[a]; return [h for h in served if abs(pos[h][0]-pa[0]) + abs(pos[h][1]-pa[1]) <= r and h != a]
V = {}
if exp == 'shuttle':
    sh = set()
    for s in shuttles(M):
        for p, t, hid in s['entries']:
            if M.tile.get(p) is not None: sh.add(M.tile[p])
    origins = [h for h in sh if h in M.conns and M.conns[h]]
    for c in (0, 2, 4, 8):
        S = Net(EXPORT); w = replace_shuttles(S, cost=c); S.build(); V[f'links{c}'] = (S, w, True)
else:
    origins = served
    for r in (2, 3, 4, 6):
        w = auto_links(M, r); V[f'auto{r}'] = (M, w, False)
        if seed == 1:
            print(f'auto r={r}: links {sum(len(v) for v in w.values())//2}, stops with a link {len(w)}, of them not a transfer stop today {sum(1 for h in w if not M.transfer.get(h))}')
res = []
for i in range(n):
    a = random.choice(origins); cand = near(a, R)
    if not cand: continue
    b = random.choice(cand); r = dict(a=a, b=b)
    x = search(M, [a], [b], mode='stock', max_hops=2000); r['today'] = x['w']; r['today_pops'] = x['pops']; r['today_l'] = legs(x)
    for k, (S, w, man) in V.items():
        x = gsearch(S, [a], [b], walks=w, max_hops=10**9, manual_walk_only=man)
        r[k] = x['w']; r[k+'_pops'] = x['pops']
        r[k+'_walkonly'] = bool(x['path']) and x.get('data') is not None and all(x['data'][y]['walked'] for y in x['path'][1:])
        r[k+'_walks'] = bool(x['path']) and x.get('data') is not None and any(x['data'][y]['walked'] for y in x['path'][1:])
        r[k+'_l'] = (sum(1 for y in x['path'][1:] if not x['data'][y]['walked']) if x.get('data') else 0) if x['path'] else None
    res.append(r)
json.dump(res, open(f'e6_{exp}_{seed}.json', 'w'))
