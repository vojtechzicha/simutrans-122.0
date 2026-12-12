# equivalence: merged stops vs the same stops split with 0-links
import os; EXPORT = os.environ.get("EXPORT", "export.json")
import random, time, sys, json
from net import Net
from search import search, truth, legs
from variants import split_composites
M = Net(EXPORT); M.build()
S = Net(EXPORT)
walks, parts = split_composites(S); S.build()
print('split stops', len(parts), 'into parts', sum(len(v) for v in parts.values()), 'links', sum(len(v) for v in walks.values()))
random.seed(int(sys.argv[1]) if len(sys.argv) > 1 else 2)
pos = {h: M.stops[h]['tiles'][0] for h in M.conns}
served = [h for h in M.conns if M.conns[h]]
comp = [h for h in parts if h in M.conns and M.conns[h]]
def near(a, r):
    pa = pos[a]; return [h for h in served if abs(pos[h][0]-pa[0]) + abs(pos[h][1]-pa[1]) <= r and h != a]
res = []
n = int(sys.argv[2]) if len(sys.argv) > 2 else 150
for i in range(n):
    # half the trips start at a split stop, half end at one; destinations within 150 tiles (local and regional)
    a = random.choice(comp) if i % 2 == 0 else random.choice(served)
    cand = near(a, 150)
    b = random.choice([h for h in cand if h in parts] or cand) if i % 2 == 1 else random.choice(cand)
    rm = search(M, [a], [b], mode='stock', max_hops=10**9)
    pa = random.choice(parts.get(a, [a])); pb = random.choice(parts.get(b, [b]))
    rs = search(S, [pa], [pb], walks=walks, mode='design', max_hops=10**9)
    tm = truth(M, [a], [b]); ts = truth(S, [pa], [pb], walks)
    res.append(dict(a=a, b=b, wm=rm['w'], ws=rs['w'], tm=tm, ts=ts, lm=legs(rm), ls=legs(rs), pm=rm['pops'], ps=rs['pops'], hm=rm['hops'], hs=rs['hops']))
json.dump(res, open(f'e2_{sys.argv[1] if len(sys.argv)>1 else 2}.json', 'w'))
same_w = sum(r['wm'] == r['ws'] for r in res); same_l = sum(r['lm'] == r['ls'] for r in res)
print('pairs', len(res), 'same weight', same_w, 'same rides', same_l, 'design==truth', sum(r['ws'] == r['ts'] for r in res), 'stock==truth', sum(r['wm'] == r['tm'] for r in res))
for r in res:
    if r['wm'] != r['ws'] or r['lm'] != r['ls']: print(r)
