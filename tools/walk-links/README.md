# Walking links: the proof scripts

A model of the route search, used to design and prove walking links (`documentation/fork-walking-links-plan.md`,
`documentation/fork-features/walking-links.md`). Input: an export of a save (`-export FILE.json`), given as
`EXPORT=FILE.json`.

- `net.py`: the passenger network from the export, `rebuild_connections` ported (catg 0, stop types); `validate()`
  compares it with the game's exported connections.
- `search.py`: `search_route` ported line by line (mode `stock`, with its quirks), the walk design without groups
  (`design`, `exact`), and `truth`, a plain shortest-path search with the same rules.
- `gsearch3.py`: the design as built: 0 links as groups, costed walks as edges, the exact search.
- `variants.py`: composite " / " stops split by touching tiles of one kind with 0 links, "Pěší přesun" buses as links,
  automatic links within a distance.
- `e2.py`–`e6.py`: the experiments of the plan (seed, trips, distance as arguments), `an4.py` sums up `e4`, `pecky.py`
  Pečky split in three.

Example: `EXPORT=save.json python3 e5.py 1 80 150` writes `e5_1_150.json` (one row per trip).
