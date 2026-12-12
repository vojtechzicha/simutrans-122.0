"""Design v2: 0-links handled as groups at relax time; costed walks as edges. Exact closure fix included."""
import heapq
V3 = True
from net import WAIT, HALT, WMIN

def groups_of(walks):
    par = {}
    def f(x):
        while par.get(x, x) != x:
            par[x] = par.get(par[x], par[x]); x = par[x]
        return x
    for a, v in walks.items():
        for b, c in v.items():
            if c == 0:
                ra, rb = f(a), f(b)
                if ra != rb: par[ra] = rb
    mem = {}
    for x in list(par.keys()):
        mem.setdefault(f(x), []).append(x)
    G = {}
    for r, ms in mem.items():
        if r not in ms: ms.append(r)
        for m in ms: G[m] = ms
    return G

def gsearch(net, starts, ends, walks=None, G=None, max_transfers=9, max_hops=2000, manual_walk_only=True):
    conns, transfer = net.conns, net.transfer
    walks = walks or {}; G = G if G is not None else groups_of(walks)
    cw = {h: {n: c for n, c in v.items() if c > 0} for h, v in walks.items()}
    cw = {h: v for h, v in cw.items() if v}
    mincw = {h: min(v.values()) for h, v in cw.items()}
    def grp(h): return G.get(h, [h])
    S = []
    for s in starts:
        for m in grp(s):
            if m not in S: S.append(m)
    E = set()
    for e in ends:
        for m in grp(e): E.add(m)
    for s in S:
        if s in E: return dict(w=0, kind='walk', path=[s], pops=0, hops=0)
    D = {}
    for e in E:
        D[e] = dict(best=65535, dest=True, depth=1, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
    heap = []; seq = 0; alloc = 0
    for s in S:
        D[s] = dict(best=65535, dest=False, depth=0, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
        seq += 1; heapq.heappush(heap, (0, -seq, s)); alloc += 1
    best_dest = [65535]
    pops = 0
    def isT(n): return transfer.get(n, False) or n in G or n in cw
    def relax(cd, h, n, total, iswalk, cost, depth, queue=True):
        nonlocal seq, alloc
        nd = D.get(n)
        def setd(dd):
            dd['par'] = h; dd['walked'] = iswalk
            dd['walks'] = cd['walks'] + (1 if iswalk else 0)
            dd['rode'] = cd['rode'] or not iswalk
            dd['costly'] = cd['costly'] or (iswalk and cost > 0)
            dd['lastc'] = (cd['lastc'] or cost > 0) if iswalk else False
        hk = min(WMIN, mincw.get(n, WMIN))
        if nd is None:
            if isT(n) and alloc < max_hops:
                if total < best_dest[0]:
                    nd = D[n] = dict(best=total, dest=False, depth=depth); setd(nd)
                    if queue:
                        alloc += 1; seq += 1; heapq.heappush(heap, (total + hk, -seq, n))
                    return True
            else:
                D[n] = dict(best=0, dest=False, depth=depth, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
            return False
        if nd['best'] != 0 and nd['depth'] > 0 and total < nd['best'] and total < best_dest[0] and alloc < max_hops:
            nd['best'] = total; nd['depth'] = depth; setd(nd)
            k = total
            if nd['dest']: best_dest[0] = total
            else: k += hk
            if queue or nd['dest']:
                alloc += 1; seq += 1; heapq.heappush(heap, (k, -seq, n))
            return True
        return False
    while heap:
        prio, _, h = heapq.heappop(heap); pops += 1
        cd = D[h]
        if cd['dest']:
            path = [h]; x = h
            while D[x]['par'] is not None:
                x = D[x]['par']; path.append(x)
            path.reverse()
            return dict(w=cd['best'] - 1, kind='ride', path=path, pops=pops, hops=alloc, data=D)
        if cd['best'] == 0: continue
        if cd['depth'] - cd['walks'] > max_transfers: continue
        members = [h] + [m for m in grp(h) if m != h and m in D and D[m]['best'] == cd['best'] and not D[m]['dest'] and D[m]['best'] != 0] if V3 else [h]
        edges = []
        for m in members:
            md = D[m]
            edges += [(m, md, n, w, False) for n, w in conns.get(m, {}).items()] + [(m, md, n, c, True) for n, c in cw.get(m, {}).items()]
        for h, cd, n, w, iswalk in edges:
            base = 1 if cd['depth'] == 0 else cd['best']
            if iswalk:
                if cd['lastc']: continue
                if n in E and not cd['rode'] and not manual_walk_only: continue
            total = base + w
            if relax(cd, h, n, total, iswalk, w, cd['depth'] + 1):
                # the rest of n's 0-group is reached at the same weight
                nd = D[n]
                for m in grp(n):
                    if m != n:
                        relax(nd, n, m, total, True, 0, nd['depth'] + 1, queue=not V3)
        for m in members: D[m]['best'] = 0
    return dict(w=None, kind='none', path=None, pops=pops, hops=alloc)
