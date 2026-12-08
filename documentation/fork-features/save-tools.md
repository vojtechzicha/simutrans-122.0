# Save tools: export, rename, strip parking, last game at start

Regions and villages have their own batch modes: `-regions FILE` (`documentation/fork-features/regions.md`: seeds the
tree and the land once; after that they are edited in the game's Regions window) and
`-villages convert|revert` (`villages.md`), and `-borders PLAN` puts towns and villages on the real borders
(`villages.md` "Real borders", plan from `tools/borders/run.sh`); like the others they are dry runs with a report
unless `-saveas` is given.
`-saveas` with a `-saveversion` before 0.122.21 turns the village halls back into placeholders first.

`simutrans -load NAME -export FILE.json` loads a game with the normal loader, writes a JSON dump
(`dataobj/savegame_export.cc`, format described in `tools/saveviewer/README.md`) and quits; add
`SDL_VIDEODRIVER=dummy -nosound -nomidi` to run it headless on macOS. `tools/saveviewer/index.html`
(with `viewer.css` and `js/`, no build step, works from `file://`) opens such a file: dashboard, diagnostics, line
timetables and graphic timetables, departure boards, station track layouts with signals and reservations, spider
maps, and a map with the real track and the trains. Lines are shown as the boards show them (board lines, in directions), stops' boards in the game's look. The export
carries what those need: each schedule entry's board texts and every stop's boards as saved, every track tile and signal
(`tracks`), each schedule entry's running time from its timetabled anchor (`run_time`, by
`simline_t::estimate_run_times` as the boards time it) and each convoy's `schedule_entry`. Keep the JSON
keys stable: the exporter and the viewer are the two halves of one format.
The running game also serves the viewer, live, at http://localhost:13390/ (`live-viewer.md`): a snapshot built in slices
while the game runs, live boards, trains and clock, and a full-screen board page.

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

## Putting a deleted town back (`towncapture`, `townrestore`, `townverify`)

Removing a town hall with the remove tool removes the whole town (`karte_t::remove_city`: every house, the town hall and
the village halls; roads, stops and lines stay). When an older save still has the town but the game went on since, three
harness commands (`tests/fork_town_restore.cc`) copy it over, run with `-load NAME -forktest SCRIPT` on copies of the saves
in a scratch work dir (`-use_workdir -singleuser`, see `tests/README.md`):

- `towncapture FILE NAME...` on the older save writes the town through `stadt_t::rdwr` (history, limits, growth,
  villages, target factories) and every tile of its buildings (building, tile index, construction time, owner, village,
  ground type, slope and grid height under it, text on the tile) and the factories that send it workers.
- `townrestore FILE [apply]` on the newer save first lists every tile where something is in the way now (a building,
  way, stop, depot, other text or object; trees, bushes and the village name a removed hall leaves on its tile are no
  obstacle), and builds nothing unless all are free. With `apply`: `add_city`, the ground as it was (foundations, height,
  slope), the buildings with their old construction time and no construction pit, `add_gebaeude_to_stadt` in load order
  (villages kept), `stadt_t::finish_rd`, the town and village labels, the factories' target cities, regions refreshed.
- `townverify FILE` compares the town on the loaded map with the file, tile by tile; run it again after reloading the
  written save.

First use, 6 Dec 2026: Uhlířské Janovice (15,576 citizens, 1,002 tiles, 14 villages) deleted by a misclick between the
09:58 and 11:05 autosaves; captured from 09:58, restored into 11:05, 0 differences after reload. An export of the result
compared with a control (the 11:05 save loaded and saved unchanged) differed only in running state (vehicle positions and
their month's figures), every other town, factory, region, line, stop and marker the same.
