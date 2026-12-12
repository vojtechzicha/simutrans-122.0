import collections, copy
from net import Net
RAIL = {'rail', 'monorail', 'maglev', 'narrowgauge', 'narrow_gauge'}

def split_composites(N, only=None):
    """split every ' / ' stop into groups of touching tiles of one kind (rail / other); 0-links between the parts.
    returns walks {h:{n:0}}, parts {orig:[ids]}"""
    nxt = 100000
    parts = {}
    walks = collections.defaultdict(dict)
    for sid, s in list(N.stops.items()):
        if ' / ' not in s['name'] or (only and sid not in only):
            continue
        kind = {t: ('rail' if s['wt'].get(t) in RAIL else 'other') for t in s['tiles']}
        left = set(s['tiles']); groups = []
        while left:
            t0 = left.pop(); g = [t0]; st = [t0]
            while st:
                t = st.pop()
                for u in list(left):
                    if kind[u] == kind[t] and abs(u[0]-t[0]) <= 1 and abs(u[1]-t[1]) <= 1:
                        left.discard(u); g.append(u); st.append(u)
            groups.append(g)
        if len(groups) < 2:
            continue
        groups.sort(key=len, reverse=True)
        ids = [sid]
        s['tiles'] = groups[0]
        for g in groups[1:]:
            ns = dict(s); ns['id'] = nxt; ns['tiles'] = g; ns['exp'] = []
            N.stops[nxt] = ns
            for t in g: N.tile[t] = nxt
            ids.append(nxt); nxt += 1
        parts[sid] = ids
        for a in ids:
            for b in ids:
                if a != b: walks[a][b] = 0
    return dict(walks), parts

def shuttles(N):
    return [s for s in N.scheds if (not s['line']) and s['name'].startswith('Pěší přesun')]

def replace_shuttles(N, cost=8, walks=None):
    walks = walks if walks is not None else collections.defaultdict(dict)
    sh = shuttles(N)
    for s in sh:
        hs = []
        for p, t, hid in s['entries']:
            h = N.tile.get(p)
            if h is not None and h not in hs: hs.append(h)
        for a in hs:
            for b in hs:
                if a != b: walks.setdefault(a, {})[b] = min(cost, walks.get(a, {}).get(b, 99))
    N.scheds = [s for s in N.scheds if s not in sh]
    return walks

def auto_links(N, radius, cost=8, need_new_schedule=True):
    """passenger stops whose tiles are within radius (Chebyshev), same owner or public; optionally only where
    one serves a schedule the other lacks"""
    grid = collections.defaultdict(set)
    serv = collections.defaultdict(set)
    for i, s in enumerate(N.scheds):
        for p, t, hid in s['entries']:
            h = N.tile.get(p)
            if h is not None: serv[h].add(i)
    for sid, s in N.stops.items():
        if s['pax'] and serv[sid]:
            for t in s['tiles']: grid[(t[0], t[1])].add(sid)
    walks = collections.defaultdict(dict)
    for sid, s in N.stops.items():
        if not (s['pax'] and serv[sid]): continue
        near = set()
        for t in s['tiles']:
            for dx in range(-radius, radius+1):
                for dy in range(-radius, radius+1):
                    near |= grid.get((t[0]+dx, t[1]+dy), set())
        for o in near:
            if o == sid: continue
            so = N.stops[o]
            if so['owner'] != s['owner'] and 1 not in (so['owner'], s['owner']): continue
            if need_new_schedule and serv[o] <= serv[sid] and serv[sid] <= serv[o]: continue
            walks[sid][o] = cost
    return dict(walks)
