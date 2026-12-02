# Save tools: export, rename, strip parking, last game at start

Regions and villages have their own batch modes: `-regions FILE` (`documentation/fork-features/regions.md`: seeds the
tree and the land once; after that they are edited in the game's Regions window) and
`-villages convert|revert` (`villages.md`); like the others they are dry runs with a report unless `-saveas` is given.
`-saveas` with a `-saveversion` before 0.122.21 turns the village halls back into placeholders first.

`simutrans -load NAME -export FILE.json` loads a game with the normal loader, writes a JSON dump
(`dataobj/savegame_export.cc`, format described in `tools/saveviewer/README.md`) and quits; add
`SDL_VIDEODRIVER=dummy -nosound -nomidi` to run it headless on macOS. `tools/saveviewer/index.html`
is a standalone page that opens such a file (lines, stops, convoys, map, settings). Keep the JSON
keys stable: the exporter and the viewer are the two halves of one format.

Renaming in a save: `simutrans -load NAME -rename LIST.tsv -saveas OUT.sve` renames stops, lines,
convoys, players, cities, factories and markers through the rename tool (`dataobj/savegame_rename.*`,
format in its header: `KIND<TAB>ID<TAB>OLD NAME or *<TAB>NEW NAME`, ids and positions as in the JSON
export) and writes `LIST.tsv.result.tsv` with a status per row; without `-saveas` it is a dry run.
A row whose old name does not match, or that would give a stop the name of another stop (loading
renames duplicates), is skipped. On Windows `steam-fork.sh rename NAME|latest LIST.tsv [OUT.sve]`
copies the save to `save/backup/NAME-<file time>.sve` first and writes a new
`NAME-renamed-<date>.sve`, never over an existing file; `rename-dry` only reports.

Removing parking: `simutrans -load NAME -strip-parking same|near=T|any [-strip-keep FILE] [-strip-mail]
[-strip-free] [-strip-report FILE] -saveas OUT.sve` (`dataobj/savegame_strip_parking.*`, design and numbers in
`documentation/fork-station-reach-plan.md` section 6) removes the `parking_(catchemnt_area_ext)*` tiles that the
station far reach makes unnecessary. Never a stop position (a schedule entry, the tiles a longer convoy stands on
around one, a road choose sign's search, a standing convoy or a reservation) or a tile of a stop named in the keep
file (one name per line); the rest outermost first, while every house, attraction and factory keeps its stops
(`same`), keeps one and loses only stops within T tiles of the nearest one it keeps or gets (`near=T`, default 2,
both ways), or keeps one (`any`); passengers, mail only with `-strip-mail`, factory goods always the same stops. It
plans with a model of every customer's stops (compared with the game's lists before anything goes), removes through
`haltestelle_t::remove` (costs as the remove tool unless `-strip-free`), compares again and refuses `-saveas` on any
difference; without `-saveas` it is a dry run. The report (TSV) lists every parking tile (removed, or kept and why:
the customer with its stops now and without the tile), the stops that disappear (made only of parking) and every
customer whose stops change. Distances are doubles: `min()` takes int and once kept 144 tiles too many.
`steam-fork.sh strip-parking NAME|latest [MODE] [KEEP.txt] [OUT.sve]` backs the save up and writes
`NAME-noparking-<date>.sve` with the report next to it (`.tsv`), `strip-parking-dry` only reports, more switches
in `STRIP_OPTS`. A stripped game needs the far reach: not for the stock exe or a `downgrade` copy, and never lower
`station_far_reach` below the value it was stripped with.

## Last game at start (`take_last_game`)

At start the game renames `autosave-pak128.cs.sve` to `temp-load.sve` and loads that (stock). Stock deleted
`temp-load.sve` first, so a session that ended without its save on quit (crash, force quit) lost the game at the next
start (it happened, 2026-11-29). The fork never deletes it (`take_last_game` in `simmain.cc`, renames only, nothing
copied): with an autosave, the old `temp-load.sve` goes to `save/backup/autosave-<pak>-previous.sve`; without one,
`temp-load.sve` of the same pakset is loaded again; if its load did not finish the last time (`temp-load.loading`
still there), it goes to `save/autosave-<pak>-crashed-<time>.sve` and the game starts without it (no crash loop).
