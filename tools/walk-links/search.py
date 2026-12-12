"""search_route ported from simhalt.cc (static version: A*-like with WEIGHT_MIN), plus the walk design.
mode 'stock'  : literal stock code (65535 start sentinel with uint16 wrap, heap key +WEIGHT_MIN), no walks
mode 'naive'  : stock code with walk edges simply added (what the reviewer warned about)
mode 'design' : walk edges with the design's fixes (start base 1, heap key +min(9, cheapest walk), walk counter,
                no costed walk-only trips, no two costed walks in a row)
"""
import heapq
from net import WAIT, HALT, WMIN

def search(net, starts, ends, walks=None, mode='stock', max_transfers=9, max_hops=2000, exact=False):
    conns, transfer = net.conns, net.transfer
    walks = walks or {}
    minwalk = net_minwalk(walks)
    for s in starts:
        if s in ends:
            return dict(w=0, kind='walk', path=[s], pops=0, hops=0, capped=False)
    D = {}
    for e in ends:
        D[e] = dict(best=65535, dest=True, depth=1, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
    heap = []; seq = 0
    alloc = 0
    for s in starts:
        D[s] = dict(best=65535, dest=False, depth=0, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
        seq += 1; heapq.heappush(heap, (0, -seq, s)); alloc += 1
    best_dest = 65535
    pops = 0; capped = False
    while heap:
        prio, _, h = heapq.heappop(heap); pops += 1
        cd = D[h]
        if cd['dest']:
            path = [h]; x = h
            while D[x]['par'] is not None:
                x = D[x]['par']; path.append(x)
            path.reverse()
            return dict(w=(cd['best'] - 1) if mode == 'design' else (cd['best'] + 1) & 0xffff, kind='ride', path=path, pops=pops, hops=alloc, capped=capped, data=D)
        if cd['best'] == 0:
            continue
        if cd['depth'] - (cd['walks'] if mode == 'design' else 0) > max_transfers:
            continue
        if mode == 'design':
            base = 1 if cd['depth'] == 0 else cd['best']
        else:
            base = cd['best']
        edges = [(n, w, False) for n, w in conns.get(h, {}).items()]
        if mode != 'stock':
            edges += [(n, c, True) for n, c in walks.get(h, {}).items()]
        for n, w, iswalk in edges:
            nt = transfer.get(n, False) or (mode != 'stock' and n in walks)
            total = (base + w) & 0xffff
            if iswalk and mode == 'design':
                # a costed walk never ends a trip that has no ride, and costed walks do not follow each other
                costly_path = cd['costly'] or w > 0
                if w > 0 and cd['lastc']:
                    continue
                if (n in D and D[n]['dest']) and not cd['rode'] and costly_path:
                    continue
            nd = D.get(n)
            def setd(dd):
                dd['par'] = h; dd['walked'] = iswalk
                dd['walks'] = cd['walks'] + (1 if iswalk else 0)
                dd['rode'] = cd['rode'] or not iswalk
                dd['costly'] = cd['costly'] or (iswalk and w > 0)
                dd['lastc'] = (cd['lastc'] or w > 0) if iswalk else False
            if nd is None:
                if nt and alloc < max_hops:
                    if total < best_dest:
                        nd = D[n] = dict(best=total, dest=False, depth=cd['depth'] + 1)
                        setd(nd)
                        alloc += 1
                        hk = WMIN if mode != 'design' else min(WMIN, minwalk.get(n, WMIN))
                        seq += 1; heapq.heappush(heap, (total + hk, -seq, n))
                    elif not exact:
                        D[n] = dict(best=0, dest=False, depth=cd['depth'] + 1, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
                else:
                    if nt and alloc >= max_hops: capped = True
                    D[n] = dict(best=0, dest=False, depth=cd['depth'] + 1, walks=0, par=None, walked=False, rode=False, costly=False, lastc=False)
            elif nd['best'] != 0 and nd['depth'] > 0:
                if total < nd['best'] and total < best_dest and alloc < max_hops:
                    nd['best'] = total; nd['depth'] = cd['depth'] + 1
                    setd(nd)
                    k = total
                    if nd['dest']:
                        best_dest = total
                    else:
                        k += WMIN if mode != 'design' else min(WMIN, minwalk.get(n, WMIN))
                    alloc += 1
                    seq += 1; heapq.heappush(heap, (k, -seq, n))
                elif alloc >= max_hops: capped = True
        cd['best'] = 0
    return dict(w=None, kind='none', path=None, pops=pops, hops=alloc, capped=capped)

_mw_cache = {}
def net_minwalk(walks):
    k = id(walks)
    if k not in _mw_cache:
        _mw_cache[k] = {h: min(v.values()) for h, v in walks.items() if v}
    return _mw_cache[k]

def legs(res):
    """rides in the path (walk steps excluded) -> transfers = rides-1"""
    if not res['path']: return None
    D = res.get('data')
    if not D: return 0
    return sum(1 for x in res['path'][1:] if not D[x]['walked'])

def truth(net, starts, ends, walks=None):
    """plain Dijkstra over (halt, rode, costly, lastc) with the same walking rules; ground truth for 'design'"""
    conns = net.conns; walks = walks or {}
    ends = set(ends)
    heap = []; best = {}
    for s in starts:
        if s in ends: return 0
        heapq.heappush(heap, (0, s, False, False, False))
    while heap:
        g, h, rode, costly, lastc = heapq.heappop(heap)
        key = (h, rode, costly, lastc)
        if key in best: continue
        best[key] = g
        if h in ends:
            return g
        if h not in starts and not net.transfer.get(h, False) and h not in walks:
            continue
        for n, w in conns.get(h, {}).items():
            heapq.heappush(heap, (g + w, n, True, costly, False))
        for n, c in walks.get(h, {}).items():
            if c > 0 and lastc: continue
            nc = costly or c > 0
            if n in ends and not rode and nc: continue
            heapq.heappush(heap, (g + c, n, rode, nc, lastc or c > 0))
    return None
