from net import Net
import os; EXPORT = os.environ.get("EXPORT", "export.json")
from gsearch3 import gsearch, groups_of
from search import search
M = Net(EXPORT); M.build()
S = Net(EXPORT)
st = S.stops[1325]
Z = [(3017,2049,2),(3018,2049,2),(3019,2049,2),(3019,2050,2),(3018,2052,2),(3023,2050,2),(3029,2052,2)]
P = [(3024,2062,2),(3027,2062,2)]
Zt = [t for t in st['tiles'] if t[:2] in [z[:2] for z in Z]]
Pt = [t for t in st['tiles'] if t[:2] in [p[:2] for p in P]]
st['tiles'] = [t for t in st['tiles'] if t not in Zt and t not in Pt]
for nid, tl, nm in ((90001, Zt, 'Pečky, žel.st.'), (90002, Pt, 'Pečky, Palackého')):
    ns = dict(st); ns['id'] = nid; ns['tiles'] = tl; ns['name'] = nm; ns['exp'] = []
    S.stops[nid] = ns
    for t in tl: S.tile[t] = nid
S.build()
names = lambda path: ' > '.join(S.stops[h]['name'].split(' / ')[0][:22] for h in path)
print('today merged, station area -> Kolín:', search(M,[1325],[1170],mode='stock',max_hops=10**9)['w'])
for label, cSZ, cSP, cZP in (('all 0', 0, 0, 0), ('station-žel.st. 0, Palackého 3', 0, 3, 3), ('station-žel.st. 0, Palackého 2', 0, 2, 2)):
    w = {1325: {90001: cSZ, 90002: cSP}, 90001: {1325: cSZ, 90002: cZP}, 90002: {1325: cSP, 90001: cZP}}
    for dest in (1170, 1487):
        r = gsearch(S, [1325], [dest], walks=w)
        print(f'{label:32s} train passengers -> {S.stops[dest]["name"][:20]:20s} weight {r["w"]}: {names(r["path"][:4])} ...')
print('from žel.st. to Poděbrady', S.conns[90001].get(1487), 'from Palackého', S.conns[90002].get(1487), 'from station (train)', S.conns[1325].get(1487))
print('today merged stop to Poděbrady', M.conns[1325].get(1487))
