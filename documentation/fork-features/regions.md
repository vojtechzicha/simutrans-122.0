# Regions (fork feature, savegame 122.19)

Design, measurements and the owner's decisions: `documentation/fork-regions-plan.md`. A tree of named regions above
the towns (the owner's game: Česko › kraj › okres), with territory, decides where out-of-town passengers go.

## Data (`dataobj/regions.*`, `region_manager_t`, static)
- `region_t`: parent (0 = top), name, code (BN, PZ: added to repeated village names), label point (where the name is
  drawn), depth (1 = top, computed). Index = id; entry 0 is unused (no region). Level names per depth (Country,
  Region, Area) are labels only.
- Territory: rings (`ring_t`: region, tile corner points) of the leaf regions; the rings of one region combine
  even-odd. `rasterize` builds a `uint16` region id per tile (`get_at(koord)`, `get_at(koord, depth)` for an
  ancestor): a scanline over each region's edges at the tiles' centre lines. 13 M tiles on the owner's map: 26 MB,
  about a second. Run after load, import, `rotate90` (the polygons turn: a corner (x, y) goes to (old_h - y, x)) and
  `enlarge_map` (new tiles: no region).
- Saved after the static states in `karte_t::save`/`load` (`region_manager_t::rdwr`, 122.19): levels, regions,
  rings. Cleared in `karte_t::destroy`. Older saves load with no regions.
- `stadt_t::region` and `region_source` (`FROM_MAP` its town hall's tile, `FROM_FILE` a city line of the import,
  `FROM_USER` the town window; saved in `stadt_t::rdwr`, 122.20; 122.19 saved a bool, read as FROM_FILE). A new
  town takes the region of its tile (constructor). An import resets map and file choices and keeps the owner's own,
  found again by their path (`find_path`), else the tile's.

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
  (the town whose town hall is at X,Y, set by hand). The report lists every town with its region and the region of
  its town hall's tile. Owner's save: every town in its real okres; only Český Těšín's town hall lies outside every
  okres (at the border) and Roztoky's on the Praha-východ side.
- The raster is a byte per tile (index into `leaf_ids`, at most 255 leaf regions; 39 MB on the owner's 7,192 x 5,403
  map). `rasterize` collects each edge's crossings with the rows' centre lines per row (an edge stored from its upper
  end, so both neighbours compute the same crossings), sorts them by region and x and fills the pairs.
- Export: `region_id`, `region_by_hand` per city, `regions` (tree), `labels` (every marker with `road_ribi`),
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
- City window: "Region:" drop-down (from the map, or any leaf region by hand; through `TOOL_CHANGE_CITY` with
  `rX,Y,ID`, 0 = from the map again) and "Destinations: in town 55%, rest of Benešov 22%, rest of Středočeský kraj
  11%, rest of Česko 11%" from `get_destination_shares`.
- City list: the town's region after its numbers, a region filter (the tree, a town counts for its region and every
  region above) and a "Regions" button for the Regions window (`gui/regions_frame.*`): the tree with towns and
  inhabitants per region, a button to its name on the map.

## Tests
`tests/scenarios/regions_share.txt` (layout `tests/layouts/regions_share.tsv`): rasterized regions with a hole, towns
in the region of their town hall, the shares against a second implementation of the rule in the harness
(`expect_destrule`), the full half for a small town, the cap for a big one, the empty middle ring (inward), a town
alone in its country (outward), 20,000 drawn destinations per town within 15 per mille (`destsample`), save/load,
rotation, `region_share 0` = stock. Harness commands: `town NAME X Y CITIZENS`, `regions FILE`, `regionshare N`,
`destshares`, `destsample`, `expect_destrule`, `settownregion NAME REGION|auto` (the town window's drop-down), `expect_destring NAME RING OP PERMILLE` (ring -1: the number of
rings), `expect_regionat X Y NAME|none`, `expect_townregion NAME REGION|none`, `expect_nogaps X0 Y0 X1 Y1 [HOLE]`
(the V-shaped border between AreaA1 and AreaA2: 16 tiles fell between them before edges were stored from their upper
end), `regiongaps [BOX]`, `regionborders DEPTH`, and screenshots `citysnap NAME FILE`, `mapsnap FILE`, `framesnap
citylist|regions FILE` (BMP files, whatever the extension).
