import random, sys, json
import os; EXPORT = os.environ.get("EXPORT", "export.json")
from net import Net
from search import search, truth, legs
from variants import split_composites
M = Net(EXPORT); M.build()
S = Net(EXPORT); walks, parts = split_composites(S); S.build()
random.seed(int(sys.argv[1]))
pos = {h: M.stops[h]['tiles'][0] for h in M.conns}
served = [h for h in M.conns if M.conns[h]]
comp = [h for h in parts if h in M.conns and M.conns[h]]
R = int(sys.argv[3])
def near(a, r):
    pa = pos[a]; return [h for h in served if abs(pos[h][0]-pa[0]) + abs(pos[h][1]-pa[1]) <= r and h != a]
res = []
for i in range(int(sys.argv[2])):
    a = random.choice(comp) if i % 2 == 0 else random.choice(served)
    cand = near(a, R)
    if not cand: continue
    b = random.choice([h for h in cand if h in parts] or cand) if i % 2 == 1 else random.choice(cand)
    pa = random.choice(parts.get(a, [a])); pb = random.choice(parts.get(b, [b]))
    r = dict(a=a, b=b, pa=pa, pb=pb)
    for nm, net, st, en, wk, mode, ex in [('m_stock', M, [a], [b], None, 'stock', False), ('m_exact', M, [a], [b], None, 'design', True),
                                         ('s_design', S, [pa], [pb], walks, 'design', False), ('s_exact', S, [pa], [pb], walks, 'design', True)]:
        x = search(net, st, en, walks=wk, mode=mode, max_hops=10**9, exact=ex)
        r[nm] = x['w']; r[nm+'_l'] = legs(x); r[nm+'_pops'] = x['pops']; r[nm+'_hops'] = x['hops']
        if nm in ('m_stock', 'm_exact'):
            r['m_stock_l'] = r.get('m_stock_l')
    r['m_truth'] = truth(M, [a], [b]); r['s_truth'] = truth(S, [pa], [pb], walks)
    res.append(r)
json.dump(res, open(f'e3_{sys.argv[1]}_{R}.json', 'w'))
