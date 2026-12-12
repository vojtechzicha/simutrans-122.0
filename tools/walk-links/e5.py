import random, sys, json, time, statistics as st
import os; EXPORT = os.environ.get("EXPORT", "export.json")
from net import Net
from search import search, truth, legs
from gsearch3 import gsearch, groups_of
from variants import split_composites, replace_shuttles, auto_links
random.seed(int(sys.argv[1])); n = int(sys.argv[2]); R = int(sys.argv[3])
M = Net(EXPORT); M.build()
S = Net(EXPORT); w0, parts = split_composites(S); S.build()
pos = {h: M.stops[h]['tiles'][0] for h in M.stops}
served = [h for h in M.conns if M.conns[h]]
origins = [h for h in parts if h in M.conns and M.conns[h]]
def near(a, r):
    pa = pos[a]; return [h for h in served if abs(pos[h][0]-pa[0]) + abs(pos[h][1]-pa[1]) <= r and h != a]
G0 = groups_of(w0)
# full design: split stops + shuttles as links (cost 4) + auto links r=4 (cost 8), on the split network
S2 = Net(EXPORT); w2, parts2 = split_composites(S2); replace_shuttles(S2, cost=4, walks=w2)
S2.build()
for a_, v in auto_links(S2, 4).items():
    for b_, c in v.items():
        if b_ not in w2.get(a_, {}): w2.setdefault(a_, {})[b_] = c
G2 = groups_of(w2)
res = []
for i in range(n):
    a = random.choice(origins) if i % 2 == 0 else random.choice(served)
    cand = near(a, R)
    if not cand: continue
    b = random.choice(cand)
    pa = random.choice(parts.get(a, [a])); pb = random.choice(parts.get(b, [b]))
    r = dict(a=a, b=b)
    x = search(M, [a], [b], mode='stock', max_hops=2000); r['today'] = x['w']; r['today_pops'] = x['pops']; r['today_hops'] = x['hops']; r['today_l'] = legs(x)
    x = search(M, [a], [b], mode='design', max_hops=10**9, exact=True); r['mexact'] = x['w']; r['mexact_pops'] = x['pops']
    x = search(S, [pa], [pb], walks=w0, mode='design', max_hops=10**9, exact=True); r['v1'] = x['w']; r['v1_pops'] = x['pops']; r['v1_hops'] = x['hops']
    for cap in (2000, 10**9):
        x = gsearch(S, [pa], [pb], walks=w0, G=G0, max_hops=cap); r[f'v2_{cap}'] = x['w']; r[f'v2_{cap}_pops'] = x['pops']; r[f'v2_{cap}_hops'] = x['hops']
        if x['path'] and x.get('data'): r[f'v2_{cap}_l'] = sum(1 for y in x['path'][1:] if not x['data'][y]['walked'])
        x = gsearch(S2, [pa], [pb], walks=w2, G=G2, max_hops=cap); r[f'full_{cap}'] = x['w']; r[f'full_{cap}_pops'] = x['pops']; r[f'full_{cap}_hops'] = x['hops']
    r['truth'] = truth(S, [pa], [pb], w0)
    res.append(r)
json.dump(res, open(f'e5_{sys.argv[1]}_{R}.json', 'w'))
