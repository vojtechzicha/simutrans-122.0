import json, glob, statistics as st
def load(p):
    r = []
    for f in glob.glob(p): r += json.load(open(f))
    return r
def better(a, b): return a is not None and (b is None or a < b)
def worse(a, b): return a is None and b is not None or (a is not None and b is not None and a > b)
for exp, R, keys in [('split', 150, ['split']), ('split', 600, ['split']), ('shuttle', 150, ['links0', 'links4', 'links8']), ('auto', 150, ['auto2', 'auto3', 'auto4', 'auto6'])]:
    res = load(f'e4_{exp}_*_{R}.json'); n = len(res)
    print(f'== {exp} R<={R}: {n} trips; today (cap 2000): found {sum(r["base_2000"] is not None for r in res)}, worse than best {sum(worse(r["base_2000"], r["base_truth"]) for r in res)}, mean queued {st.mean(r["base_2000_hops"] for r in res):.0f}, capped (hops>=2000) {sum(r["base_2000_hops"]>=2000 for r in res)}')
    for k in keys:
        for cap in (2000, 8000, 10**9):
            K = f'{k}_{cap}'
            b = sum(better(r[K], r['base_2000']) for r in res); w = sum(worse(r[K], r['base_2000']) for r in res)
            gain = [r['base_2000'] - r[K] for r in res if r[K] is not None and r['base_2000'] is not None and r[K] < r['base_2000']]
            fewer = sum(1 for r in res if r[K] is not None and r['base_2000'] is not None and r[K+'_l'] is not None and r['base_2000_l'] is not None and r[K+'_l'] < r['base_2000_l'])
            walkuse = sum(1 for r in res if r.get(K+'_walks'))
            print(f'  {k:7s} cap {cap if cap<10**9 else "none":>5}: found {sum(r[K] is not None for r in res)}, better {b} (mean -{st.mean(gain) if gain else 0:.1f}), worse {w}, fewer rides {fewer}, route uses a walk {walkuse}, mean queued {st.mean(r[K+"_hops"] for r in res):.0f}, max {max(r[K+"_hops"] for r in res)}, mean popped {st.mean(r[K+"_pops"] for r in res):.0f} (today {st.mean(r["base_2000_pops"] for r in res):.0f})')
