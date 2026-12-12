"""Model of the Simutrans fork's passenger network, ported from simhalt.cc (rebuild_connections, search_route)."""
import json, heapq, collections, random
WAIT, HALT = 8, 1
WMIN = WAIT + HALT
REGULAR, TERMINAL, ALL_OFF, ONLY_LOAD, ONLY_UNLOAD, HOLD = range(6)
def rides_through(t): return t not in (TERMINAL, ALL_OFF)
def plans_arrival(t): return t not in (ONLY_LOAD, HOLD)
def plans_departure(t): return t not in (ALL_OFF, ONLY_UNLOAD, HOLD)

class Net:
    def __init__(self, path):
        d = json.load(open(path))
        self.d = d
        self.S = d['settings']
        self.stops = {}
        self.tile = {}
        for s in d['stops']:
            self.stops[s['id']] = dict(id=s['id'], name=s['name'], owner=s['owner_id'],
                pax=bool(s['enabled'].get('passengers')),
                tiles=[(t['x'], t['y'], t['z']) for t in s['tiles']],
                wt={(b['pos']['x'], b['pos']['y'], b['pos']['z']): b.get('waytype') for b in s['buildings']},
                exp=s['connections'])
            for t in self.stops[s['id']]['tiles']:
                self.tile[t] = s['id']
        # schedules: every line once, every lineless convoy once (as registered at the halts)
        self.scheds = []
        for l in d['lines']:
            if 0 in l['goods_categories']:
                self.scheds.append(dict(name=l['name'], owner=l['owner_id'], line=True,
                    entries=[((e['pos']['x'], e['pos']['y'], e['pos']['z']), e['stop_type'], e.get('halt_id')) for e in l['schedule']['entries']]))
        for c in d['convoys']:
            if c['line_id'] is None and c.get('schedule') and any(v['goods_catg'] == 0 for v in c['vehicles']):
                self.scheds.append(dict(name=c['name'], owner=c['owner_id'], line=False,
                    entries=[((e['pos']['x'], e['pos']['y'], e['pos']['z']), e['stop_type'], e.get('halt_id')) for e in c['schedule']['entries']]))

    def halt_at(self, pos, hid):
        return self.tile.get(pos, None) if self.tile.get(pos) is not None else None

    def build(self):
        """rebuild_connections for every halt, catg 0; returns conns {h:{n:w}}, transfer {h:bool}"""
        sched_halts = []
        by_halt = collections.defaultdict(list)
        for i, s in enumerate(self.scheds):
            hs = [(self.tile.get(p), t) for (p, t, hid) in s['entries']]
            sched_halts.append(hs)
            for h, t in hs:
                if h is not None and (not by_halt[h] or by_halt[h][-1] != i):
                    by_halt[h].append(i)
        conns, transfer = {}, {}
        for H, idxs in by_halt.items():
            if not self.stops[H]['pax']:
                continue
            c = {}
            consecutive = set(); maxc = 0; changes = False
            for i in idxs:
                hs = sched_halts[i]; n = len(hs)
                si = 0
                while si < n and hs[si][0] != H: si += 1
                si += 1
                prev = H; cs = set()
                agg = WAIT
                home = hs[(si - 1) % n]
                blocked = not plans_departure(home[1])
                for j in range(n):
                    h, t = hs[(si + j) % n]
                    if h is None: continue
                    if h == H:
                        if prev != H:
                            consecutive.add(prev); cs.add(prev); prev = H
                        if not rides_through(t): changes = True
                        agg = WAIT; blocked = not plans_departure(t)
                        continue
                    agg += HALT
                    add = (not blocked) and plans_arrival(t)
                    if self.stops[h]['pax']:
                        if prev == H:
                            consecutive.add(h); cs.add(h)
                        prev = h
                        if add and agg < c.get(h, 1 << 30):
                            c[h] = agg
                    if not rides_through(t): blocked = True
                maxc = max(maxc, len(cs))
            conns[H] = c
            transfer[H] = bool(consecutive) and not (len(consecutive) == maxc and not changes)
        self.conns, self.transfer = conns, transfer
        return conns, transfer

    def validate(self):
        bad = 0; tot = 0; badt = 0
        for H, s in self.stops.items():
            exp = {c['halt_id']: c['weight'] for c in s['exp'] if c['catg_index'] == 0}
            expt = {c['halt_id']: c['is_transfer'] for c in s['exp'] if c['catg_index'] == 0}
            got = self.conns.get(H, {})
            tot += 1
            if exp != got: bad += 1
            for n, it in expt.items():
                if self.transfer.get(n, False) != it: badt += 1
        return tot, bad, badt
