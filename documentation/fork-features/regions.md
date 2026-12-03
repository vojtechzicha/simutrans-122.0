# Regions (fork feature, savegame 122.19, land as tiles 122.22)

Design, measurements and the owner's decisions: `documentation/fork-regions-plan.md`. A tree of named regions above
the towns (the owner's game: Česko › kraj › okres), with territory, decides where out-of-town passengers go.

## Data (`dataobj/regions.*`, `region_manager_t`, static)
- `region_t`: parent (0 = top), name, code (BN, PZ: written into repeated village names once, `stadt_t::write_village_codes`), label point (where the name is
  drawn), depth (1 = top, computed). Index = id; entry 0 is unused (no region). Level names per depth (Country,
  Region, Area) are labels only.
- Land (since 122.22 the saved truth): a byte per tile, the index of its bottom region (`leaf_ids`, at most 255
  regions with land; `get_at(koord)`, `get_at(koord, depth)` for an ancestor). Only regions without sub-regions own
  land (`is_bottom`). `rotate90` turns the raster, `resize` (enlarge_map) adds tiles of no region.
- Ids never shift: a merged region stays as `removed` (`get` returns NULL for it).
- Saved after the static states in `karte_t::save`/`load` (`region_manager_t::rdwr`): levels, regions (with
  `removed`), then per row runs of (region id, length) (122.22; the owner's map: about the size of the old outlines,
  the save 174.8 MB against 175.6 MB). 122.19 to 122.21 saved outlines (`ring_t`, tile corners, even-odd per
  region): read into `legacy_rings` and rasterized by `finish_load` (a scanline over each region's edges at the
  tiles' centre lines). Saving as one of those versions writes each row run as a rectangle. Older saves load with no
  regions. Cleared in `karte_t::destroy`.
- One rule for towns (the owner, 2 Dec: an import is one-off, no hidden "by hand" state): `stadt_t::region` is the
  region of its town hall's tile (`assign_cities` after loading and after every change of land; `check_bau_townhall`
  when the town hall moves; a new town in the constructor). Moving a town gives its ground to the other region
  (`move_town`, `get_town_ground`: the tiles within its limits and 3 more that lie within 2 tiles of one of its
  buildings, village halls not counted, and are no other town's building; the town hall's tile always).
- Saves of 122.19 to 122.21 kept `region_source` (map, import city line, town window); `migrate_towns` at load gives
  the ground of every town placed apart from its tile to its saved region, once. Owner's save of 2 Dec: Roztoky
  (Praha-západ by its real namesake, town hall on the Praha-východ side) moves 3,544 tiles; the other 166 towns keep
  the region the import gave them (harness `townregions` against the import report). Each moved town is logged.

## Where passengers go (`stadt_t::recalc_rings`, `find_destination`)
- Stock: one weighted pick over `target_cities` (all towns, itself included, `weight_by_distance`). That pick still
  decides in town or out, so the in-town share is the stock one.
- Out of town, with regions: rings by how many of the town's regions (from the top) the other town shares: ring 0 the
  rest of its okres, ring 1 the rest of its kraj, ring 2 the rest of its country, ring 3 the rest of the map (towns of
  no region included). Ring shares (`ring_threshold`, cumulative of 1 << 16): each ring takes `region_share` percent
  of what is left times min(1, ring population / own population); an empty ring gives its part to the nearest
  non-empty ring inside it (Praha: a kraj of one okres), or with none inside passes it outward; the outermost
  non-empty ring takes the rest. Then a town of the ring by the stock weights. One more `simrand` per out-of-town
  trip; none without regions.
- Stock path (no `ring_count`): no regions, no region for the town, or `region_share` 0. Factory and tourist branches
  are unchanged; mail follows the same rule.
- Rebuilt in `recalc_target_cities` (load, every month), `add_target_city` (a new or reassigned town, for every other
  town), `remove_target_city`, and for every town after an import or a region change (`region_manager_t::refresh_cities`). `get_destination_shares` gives in town and per ring (for windows).
- `region_share` (simuconf.tab, Settings > Economy next to tourist_percentage, saved 122.19, default 50); a value in
  simuconf.tab wins at load (`env_t::region_share_override`), as `station_far_reach`.

## Import
- `tools/regions/make_regions.py` (`uv run`, numpy, scipy, shapely 2.1) lays the RÚIAN okres and kraj borders from
  the `administrative-maps` repo (`build/raw/*.geojson`, EPSG:5514) onto the map.
  - Control points: towns with one real namesake and the village placeholders (public service marker on a road piece
    with no connection, the export's `labels`) matched to the nearest real municipality or part of one within 15 km.
    A frame of affine-placed points far outside keeps the warp continuous to the edge of the map. Points that fold the
    warp (a wrong namesake, a placeholder out of order) are dropped one by one until no triangle is flipped; the
    script lists them.
  - Tiles: every tile's centre is warped (piecewise affine over the control points, game -> real) and looked up in
    the okres polygons (dissolved from the municipalities); tiles of the country in no okres (the municipalities do
    not tile it exactly) take the nearest okres. The rings are traced from that raster along tile edges, so
    neighbouring okresy share every edge and no tile falls between them; label points are the tiles farthest from
    each region's border.
  - Towns with a real namesake (the nearest of several) get a `city` line with its okres, whatever tile their town
    hall is on.
  - Owner's save (2 Dec): 1,511 control points (28 dropped), held-out error median 8.9 tiles; 13.3 M tiles in the
    country, 3,748 filled from the nearest okres; 479 rings with 176,000 points (1.8 MB file); 16 s.
- `-regions FILE` batch mode (simmain; `-regions-report FILE`, default regions-report.tsv; only with `-saveas`, else
  a dry run) and harness `regions FILE`: `region_manager_t::import_file`. Format: `level DEPTH NAME`, `region ID
  PARENT CODE LABEL_X LABEL_Y NAME` (ids from 1, parents first, `-` for none), `ring ID X,Y X,Y ...`, `city X Y ID`
  (the town whose town hall is at X,Y: its ground goes into that region). An import replaces the tree and the land
  (it seeds them, the editing is in the game). The report lists every town with its region. Owner's save: every town in its real okres; only Český Těšín's town hall lies outside every
  okres (at the border) and Roztoky's on the Praha-východ side.
- The raster is a byte per tile (39 MB on the owner's 7,192 x 5,403 map). `rasterize` collects each edge's crossings
  with the rows' centre lines per row (an edge stored from its upper end, so both neighbours compute the same
  crossings), sorts them by region and x and fills the pairs.
- Export: `region_id` per city (`region_by_hand` always false, `region_source` "map" since 122.22, kept for the viewer), `regions` (tree), `labels` (every marker with `road_ribi`),
  `region_share` in the settings.

## In the game
- Borders and names on the map (`gui/region_overlay.*`): `env_t::region_borders` = the deepest level shown (0 off;
  simuconf `region_borders`, not saved), switched by the simple tool `TOOL_REGION_BORDERS` (key B, else K or J, unless
  menuconf binds it; default_param a depth) and Display settings > Map "Region borders". In the overlay pass of
  `main_view_t::display` each ground tile draws its north and west edge where the region differs at a shown level:
  country red 3 px, region (kraj) purple 2 px, area (okres) white 1 px, all with a dark shadow; not in underground
  view. Then the names at the label points of the shown levels: the upper levels in capitals in their border colour,
  the deepest in the region's colour, in a box bigger than the stop names, bold.
- Ground info window: the region path of the tile.
- Minimap: "Show regions" in the background drop-down (`minimap_t::MAP_REGIONS`): each leaf region in its colour,
  the borders of the level above it black.
- Regions window (`gui/regions_frame.*`, the city list's "Regions" button) is the editor, single player only: the tree
  with towns and inhabitants per region; the card of the chosen region: name and code (Enter), the path with a button
  to its label, towns, inhabitants and tiles; land tools for a bottom region: Paint land, Outline, Add towns, Undo
  (the last stroke, outline or town), the brush size; tree tools: New sub-region (the first takes all the land and
  towns of its parent), Merge into... and Move under... (a region picked on the map or the minimap: merge at the
  region's own level, move at the level above), New top region. While it is open the borders of the moment it opened
  are drawn dashed (`take_snapshot`), and Shift with the brush gives tiles back to them. Refusals come as messages:
  a cycle, a region with land as a parent, merging across levels, a ninth level, a 256th region with land.
- Its map tool (`gui/region_edit.*`, `TOOL_EDIT_REGION`, general tool, refused in network games): brush (a square of
  1-31 tiles, along the whole drag even when the mouse jumps; the towns' regions and rings are redone once on
  release, the minimap's pixels at once), Shift gives back, Ctrl+click on a town's building moves the town with its
  ground; outline (clicks set corners, a click on the first closes it; only tiles of no region inside join:
  `get_outline_tiles`); towns (a click on a town's building moves it); pick (for a `region_pick_listener_t`: the
  Regions window, later the town window and the city list; also a click on the minimap). While it is selected every
  level's borders are drawn, the region painted (or the one under the mouse when picking) is tinted in its colour, an
  outline in progress is drawn, and a box by the mouse says what a click does ("Praha-západ - Ctrl+click: Roztoky
  moves to Benešov - Shift: give back"). `land_count` changes with the land (minimap, overlay), `change_count` with
  the tree and the towns (windows). The tool is a move tool in every mode (`move_has_effects`), so the
  interaction checks each hovered tile and the tint and hint follow the mouse; a drag starts at the press tile
  (the interaction checks it again when the drag starts); a button let go over a window ends the stroke at the next
  hover.
- After every edit (`after_change`): each town takes its town hall's tile's region and says so in a message when
  it changed ("Roztoky now belongs to Praha-západ." — a brush stroke may cross a town hall), every town rebuilds its
  rings (a moved or merged region changes them without any town changing region), regions with land and no name
  point get one (`place_missing_labels`: the centre of their land if it lies in it, else the nearest tile of it),
  the villages' texts are refreshed. Shift leaves tiles whose old owner was merged or got sub-regions since.
- Not verified live with the mouse on the Mac (the harness drives the tool's check_pos/move/work as the
  interaction does); editing is single player only, not through network tools.
- City window (`gui/city_info.*`): "Region:" a badge in the region's colour (`gui_region_swatch_t`) with its name; a
  click picks a bottom region on the map or the minimap (the window is a `region_pick_listener_t`), and the town moves
  there with its ground (`TOOL_CHANGE_CITY` `rX,Y,ID`, one undoable stroke). The Destinations tab: a table of where
  the trips go: in town, the rest of each region up the tree, elsewhere, with towns, inhabitants and share of trips
  (`get_destination_shares`; rings without towns left out; refreshed every 2 s while shown).
- City list: the town's region after its numbers, a region filter as a badge (a click picks a bottom region on the
  map, the arrow widens it to the region above, All clears it; a town counts for its region and every region above) and a "Regions" button for
  the Regions window, also when the game has no regions yet.

## Tests
`tests/scenarios/regions_share.txt` (layout `tests/layouts/regions_share.tsv`): rasterized regions with a hole, towns
in the region of their town hall, the shares against a second implementation of the rule in the harness
(`expect_destrule`), the full half for a small town, the cap for a big one, the empty middle ring (inward), a town
alone in its country (outward), 20,000 drawn destinations per town within 15 per mille (`destsample`), save/load,
rotation, `region_share 0` = stock; a town moved with its ground and undone, a 122.21 save with a town apart from its
tile (`forcetownregion`, `saveas ... 0.122.21`) moving its ground at load, a new import starting over. Harness commands: `town NAME X Y CITIZENS`, `regions FILE`, `regionshare N`,
`destshares`, `destsample`, `expect_destrule`, `settownregion NAME REGION` (the town window's drop-down), `undoregion`, `townground NAME`, `forcetownregion NAME REGION`, `expect_destring NAME RING OP PERMILLE` (ring -1: the number of
rings), `expect_regionat X Y NAME|none`, `expect_townregion NAME REGION|none`, `expect_nogaps X0 Y0 X1 Y1 [HOLE]`
(the V-shaped border between AreaA1 and AreaA2: 16 tiles fell between them before edges were stored from their upper
end), `regiongaps [BOX]`, `regionborders DEPTH`, and screenshots `citysnap NAME FILE`, `mapsnap FILE`, `framesnap
citylist|regions FILE` (BMP files, whatever the extension).
