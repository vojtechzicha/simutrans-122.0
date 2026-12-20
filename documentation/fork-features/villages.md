# Villages (fork feature, savegame 122.21)

Design and the owner's decisions: `documentation/fork-regions-plan.md` section 4 (owner, 2 Dec: villages reassignable by
hand, a hall generates citizens at half the town hall, real art from the pakset session). A village is a named part of
a town around a village hall; it does not change where passengers go (it counts as its town).

## Model
- `stadt_t::village_t` {id, hall tile, name} in `stadt_t::villages`; `next_village_id` keeps ids stable (a removed
  village's id is not reused). Saved in `stadt_t::rdwr` (122.21), the hall tiles rotate with the town.
- Every building of a town has `gebaeude_t::village` (0 = the core, named after the town; saved in `gebaeude_t::rdwr`,
  122.21). A building added to a town (`add_gebaeude_to_stadt`, not while loading) takes `nearest_village`: the
  village whose hall is nearest (`koord_distance`, |dx| + |dy|), the town hall standing for the core. A hall keeps its own id.
  `assign_villages_by_distance` redoes the whole town (after placing many halls); `remove_village` (from the hall's
  destructor) gives its buildings to the nearest other hall. A building of several tiles goes by its first tile.
- The hall's name is the ground text of its tile, as a town's name on its town hall, so the map shows it like the
  placeholder marker did; renaming or removing a village changes it.

## The hall
- `building_desc_t::village_hall` (40, makeobj `type=villagehall`, 1x1; `hausbauer_t::village_halls`). The pakset's
  `VZ-VillageHalls-city.pak` (2 Dec): Stary and Venkovsky from 1800, Povalecny from 1950, Renovovany from 1995 (4
  layouts, front 0 south, 1 east, 2 north, 3 west; Venkovsky has no snow images). `hausbauer_t::get_village_hall` picks
  among those available that year and climate by a hash of the tile, so a village keeps its look.
- A town building (`is_connected_with_town`): it is in the town's `buildings`, its town is restored at load. It counts
  at `stadt_t::get_village_hall_level()`, half the town hall's level (at least 1; level 25 in the owner's game, so 12):
  the weight in `buildings` (so the inhabitants, 6 per weight), the passengers and the mail of `step_passagiere`,
  `get_passagier_level` and `get_mail_level`. `check_bau_townhall` refreshes the halls' weights after the town hall
  changes. A customer of the station far reach like any town building (`add_gebaeude_to_stadt` updates its tile).
- It does not stretch the town's limits (`pruefe_grenzen` and `recalc_city_size` leave halls out, like headquarters):
  the real villages often lie far out (232 of the owner's 1,476 placeholders outside their town's limits, 88 over 50
  tiles), and the limits are where the town grows and what `find_nearest_city` looks at.
- Since 8 Dec 2026 neither do the villages' houses: only the core (village 0) makes the limits (`core_tiles` counts
  its tiles for the density test; `refresh_limits` after `assign_villages_by_distance`, `remove_village`, the reassign
  tool and a plan). With the real borders a town's villages lie over its whole POU or ORP: counted, they would have
  stretched Benešov's limits over about 400 x 330 tiles, and the town grows houses anywhere in its limits. A house the
  town builds takes the nearest hall, so one nearer a village hall than the town hall stays out of the limits too.

## Moving a hall
- `village_tools_t::move_hall( welt, from, to )` (2026-12-20, the owner: Kamenice's hall from 2701,2357 to 2702,2358):
  the same hall on the new tile, facing a road there (`layout_facing_road`), then the old one is taken down; the
  village keeps its id, name and every building (`stadt_t::move_village_hall`: the old hall gets a village id nobody
  has, since its destructor removes its village and would give the buildings to the nearest other hall), the name
  moves to the new tile, the old tile is left empty. The new tile must suit a hall like the New village tool's
  (`hall_tile_error`: flat, free but for trees, bushes, smoke and power lines). No button yet: harness
  `movehall X Y NX NY` on a loaded save, then `save`. Applied to the owner's saves of 20 Dec 20:04/20:05 (FORK-CZR-VZ
  and the autosave, the same moment): Kamenice (Říčany, id 41) with its 247 buildings; originals in
  `save/backup/*-before-kamenice-hall.sve`. Scenario `villages_move_hall`.

## Converting the placeholders (`dataobj/villages.*`, `village_tools_t`)
- A placeholder: a public service marker on a road piece with no connection (`road_ribi` 0). Kept (with the reason
  in the report): text with a colon or comma, a bridge or tunnel, more than the road and the marker on the tile, a
  stop tile.
- `convert`: first every placeholder's town (`town_for`: the town of the nearest town building within 64 tiles, not a
  hall, else `find_nearest_city`), then each marker and road piece goes and the hall is built facing the first
  neighbour with a road (south, east, north, west), then the buildings whose nearest hall is one of the new ones move to it (the
  others stay, also those moved by hand, so converting again after adding placeholders keeps them) and every town
  rebuilds its destination rings (inhabitants changed).
- `revert`: every hall back to a road piece with a public service marker of its name. `-saveas` with a
  `-saveversion` before 0.122.21 reverts first, so a save for an exe without villages keeps the placeholders.
- `-villages convert|revert` batch mode (`-villages-report FILE`, default villages.tsv; without `-saveas` a dry run),
  harness `villages convert|dry|revert`.
- Owner's save (2 Dec, a copy, with the regions imported first): 1,474 villages, 2 kept (not plain names), 73 s with
  the import and the save. Benešov: 11 villages of 31-228 buildings, 601 in the core; Tábor (4 buildings): 9 halls.
  Shares after the conversion: Benešov in town 55 %, okres 22 %, kraj 11 %, rest 11 % (unchanged), Kolín 63/18/10/10,
  Louny 19/11/35/35, Pelhřimov 10/0/45/45.
- On that copy: no placeholder on a slope; of the 1,474 halls 1,061 have a passenger stop in the Reach, 381 only one
  through the far reach, 32 none (`villagestats`). Saved as 0.122.0 it loads with its 1,476 placeholders back.
- Export: `villages` per city (id, name, hall, buildings).

## Names
- Codes by hand (savegame 122.23, the owner, 3 Dec): a town or village name may end in a code in brackets
  ("Bystřice [BN]", the owner's stop-name convention). The map, the windows, lists and messages leave it out
  (`stadt_t::strip_name_code`: the last " [...]" at the end, unless the name is nothing else); the rename fields of
  the town and village windows, new stop names, the export and the rename list keep it. Nothing adds a code by itself:
  a second "Lhota" stays plain until it is given one (the owner did not want the first one's stops named without a
  code until a second appeared).
- Towns: `stadt_t::get_name()` is the shown name (`shown_name`, not saved), `get_full_name()` the written one. The
  town hall's tile text is the shown name (`set_name`, `finish_rd` for older saves whose tile has the full name).
- Villages: `village_t::name` as written, `village_t::display` without the code; `get_village_name` and
  `get_village_display_name` (the town's for the core). `refresh_village_texts` (after loading, a regions import, the
  conversion and every village change; bumps `stadt_t::village_change_count` for windows) sets the display and the
  hall tile's text.
- `stadt_t::write_village_codes`: a village whose name has no code and whose shown name occurs more than once among
  the map's villages and towns gets " [CODE]" of the okres its hall stands in (the deepest region with a code). Runs
  once when a save before 122.23 loads (those showed the code without writing it), and for the new halls of a
  placeholder conversion. On a copy of the owner's save of 2 Dec: 152 of 1,474 names ("Sedlec [PH]", "Chrášťany
  [KO]"). Left as they were: two towns named Jesenice (towns never got a code) and pairs in one okres, which get the
  same code ("Ovčáry [KO]" twice at 3237,2096 and 3239,2095, "Karlštejn [BE]", "Lety [PZ]").
- New stops (`haltestelle_t::create_name`) use the written name of `village_at( k )` (with its code): the village of
  the nearest building of the town within 4 tiles (so buildings moved by hand count), else of the nearest hall.
  Existing stop names do not change.
- A building's info window says "Village: ...".

## On the map
- The main view shows a village's name as the text of its hall's tile, like a town's on its town hall.
- The map window (minimap) in town mode (owner, 3 Dec: "villages on map, less visible than towns"):
  `minimap_t::draw_village_names` draws each village's shown name in light grey (`COL_GREY5`) with a thin black outline
  beside a small mark on its hall, after the towns. The towns' names are now bold white (two copies a pixel apart) with
  a black outline. The first version had plain grey villages over the plain white stock town names: the owner found it
  "totally unreadable" on the light green (Mladá Vožice, Pacov at 2:1); the outline reads on any ground and the
  weight keeps towns above villages. Only at 1:1 and closer (zoomed out further they crowd out the towns'
  names). The town names take their room first, then the villages by size (buildings, counted once per change of
  villages or month): a name that would cover another name, with a few pixels around it, is left out. Checked with
  `minisnap` on a copy of the owner's save (Benešov at 1:1 and 2:1, Praha's east at 1:1).

## Windows and tools
- Village window (`gui/village_info.*`, opened by the hall's info click and the town window's Villages tab; one per
  village, magic = town address + 1 + id): the name (renamed through `TOOL_CHANGE_CITY` "NX,Y,name"), its town (a
  button to the town window), its region path and buildings; Reassign buildings, Other look (`TOOL_CHANGE_CITY`
  "LX,Y": the next hall of those available that year and climate, the same layout), Remove village ("XX,Y": the hall
  is torn down). Closes itself when the village is gone.
- Town window: a Villages tab beside the charts: New village (`TOOL_BUILD_VILLAGE_HALL`, default_param the town's
  index: a hall on the clicked flat tile, named "New village", facing a road; trees, bushes and smoke on the tile go (a
  power line stays), anything else refuses with "needs a free tile", a slope with "needs a flat tile" (until 3 Dec any
  object refused it with "No suitable ground!", so most tiles of the owner's wooded map); its window opens on the client that
  built it; public service only in network games), the core and every village with its building count, a button to
  its hall and one to its window.
- Reassign tool (`tool_reassign_city_t`): default_param "TOWN" (the town window, as before) or "TOWN,VILLAGE" (the
  village window; 0 the core): the buildings in the box go into that village (of another town: into the town first);
  town halls stay, and other villages' halls in the village mode; the frames show the village's buildings only
  (`stadt_t::show_buildings_of( city, village )`). In the town mode a hall of another town takes its whole village
  along (`stadt_t::move_village_to`: the village gets a new id in the new town, its buildings follow).

## Tests
`tests/scenarios/villages_tools.txt`: the conversion writes the codes into a name in two okresy, shown without them
(and on the hall's tile), the other keeps its code after renaming one; a town named "Beta [BB]" shows "Beta" and its
new stop starts with "Beta [BB]"; a name repeated by hand stays plain, also after save/load, and gets its okres codes
when saved as 0.122.22 and loaded; the village window's reassign of a box (town hall stays); the town window's reassign of another town's
hall moves its village; New village, rename, other look, remove; a new stop among buildings moved into a village takes
its name; save/load. Harness: `villagereassign TOWN VILLAGE|core X0 Y0 X1 Y1`, `townreassign TOWN X0 Y0 X1 Y1`,
`newvillage TOWN X Y`, `minisnap X Y IN OUT FILE`, `renametown TOWN = NAME`, `expect_townshown TOWN = TEXT`, `villagetool L|X|N VILLAGE [= NAME]`, `expect_shown VILLAGE = TEXT`, `expect_boxvillage X0 Y0
X1 Y1 VILLAGE|core TOWN`, `stopin X0 Y0 X1 Y1 STOPDESC`, `expect_stopname TEXT`, `villagesnap FILE VILLAGE`,
`citysnap NAME FILE TAB`.

## Tests (core)
`tests/scenarios/villages_basic.txt` (addon `fork-villages-placeholder`): four placeholders around a town (two in it,
one 90 tiles out, one "jih: směr Alpha"); a dry run changes nothing; the conversion gives three villages (halls at
half the town hall, customers of the far reach), the fourth stays; every building with its nearest hall; the far hall
leaves the limits alone; save/load and rotation; tearing a hall down; revert gives the placeholders back. Harness:
`placeholder X Y NAME` (the nearest free flat tile without a road beside it), `villages`, `expect_village X Y NAME`,
`expect_villages TOWN N`, `villageinfo TOWN`, `newvillage_tree TOWN X Y` (a tree on the tile first), `expect_hall X Y`, `expect_hallnamed NAME`, `expect_nearest TOWN`,
`marklimits`/`expect_limits TOWN`, `expect_placeholder X Y 0|1`, `expect_placeholders N`, `removehall X Y`,
`removehallnamed NAME`. (`koord::get_str` returns one static buffer: one call per printf.)

## Real borders (8 Dec 2026)
The owner asked for every town's and village's houses as in reality, so that new building follows the real borders
(only houses matter; empty land may stay wrong). His rules: a house goes to the town of its real obec; else to the
town of its obec's POU seat ("obce s pověřeným obecním úřadem count"); else of its ORP seat; a village whose obec has
neither seat on the map is deleted; every obec with houses and no hall gets a village; Praha splits by správní obvod
into Praha 1–22 and its městské části (Praha-Petrovice ...) are villages, as Brno's and Ostrava's were already.
- `tools/borders/` works it out (`run.sh` does every step on a copy): the save's houses (harness `buildingdump`),
  the export (villages, towns), RÚIAN from `../administrative-maps` (obce, POU, ORP with their seats) and `fetch.py`
  (katastrální území, Praha's správní obvody, městské části of the split cities, POU seats), and the owner's
  calibration anchors from `../simutrans-map/tools/corridor/anchors.json` (stops matched to real stops). `analyze.py`
  fits the real map onto the game (piecewise affine over 8,341 points: 7,328 anchors, the halls and towns matched by
  name, with typos and accents allowed within 15 km; a left-out point lands 2.7 tiles off in the middle case in
  Bohemia, 8.9 in Moravia, where there are no anchors), puts every house in its obec, katastrální území and městská
  část, and every hall in the obec of its name. `cases.py` drew the review page
  (https://claude.ai/artifact/XGEB4Z1EgFemGm8NrNmzLm).
- `plan.py` writes the plan with the owner's choices on that page: the 33 halls of unbuilt ORPs go (Adamov [BK], a
  POU seat itself, stays); east of tile x 4266 (Moravia) only whole villages move, no house by position and no new
  village (the fit is too loose there: it put 1,071 houses of Brno's městské části outside Brno); a piece of a
  settlement of 5 houses or fewer, all within 4 tiles of the border, follows the rest; no new village below 5 houses
  (those go to the nearest village of their town); the 25 hall names that matched only through a typo or an accent
  get the real spelling (code kept). A new village is named after its obec or městská část, and its hall stands on
  the nearest free flat tile to the house nearest the middle of its houses, by a road if one is within 12 tiles;
  `write_village_codes` adds the okres code to a repeated name. Town halls stay in their core.
- `-borders PLAN [-borders-report FILE] -saveas OUT` (`village_tools_t::apply_plan`, dry run without `-saveas`): lines
  `rename HX HY NAME`, `delete HX HY`, `move HX HY TX TY`, `new KEY X Y TX TY NAME`, `house X Y TX TY core|h:HX,HY|n:KEY`
  (halls by their tile, towns by their town hall's), applied in that order; then every town's limits, the target
  lists of the towns that changed, the codes and the destination rings. The report has a line for every operation
  but the houses that applied.
- `check.py` compares a `buildingdump` of the result with the plan. On a copy of the owner's game of 8 Dec (146,933
  houses, 1,482 halls): 33 deleted, 650 moved, 25 renamed, 229 new villages (16,717 houses), 255 sliver houses kept
  with their settlement, 47,106 houses in another town and 18,254 in another village of their town; 146,760 houses as
  planned, 5 not: "Domek_1" houses the town lists at a tile that holds only a road (an old inconsistency of the save,
  left as it is).
- Tests: `tests/scenarios/real_borders.txt` (rename, delete, move, new, houses into a village of the own town and of
  another town's new village, a line that fails, dry run, limits from the core, save/load). Harness: `planreset FILE`,
  `planline FILE OP TOKENS...` (`@TOWN` its town hall's x, y; `%VILLAGE` the hall's; `h%VILLAGE` a house line's
  reference), `planbox FILE TOWN X0 Y0 X1 Y1 TOTOWN REF`, `borders FILE [dry] [N]`, `expect_corelimits TOWN`,
  `buildingdump FILE`, `tileobjs X Y`.
