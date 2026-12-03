# Regions and villages: design (2026-12-02)

Implemented: `documentation/fork-features/regions.md` (savegame 122.19/122.20) and `villages.md` (122.21); those
files describe the code, this one the design as decided.

What the owner asked for: villages, which are places with a 1x1 village hall (a new object). A village belongs to its
city, names a part of it, and names may repeat. Above the cities, a tree of regions; in the owner's game
Country › Region › Area › City (› Village), which is Česko › kraj › okres › city. Regions change where passengers go;
villages count as part of their city there. Regions must be visible in the game.

Owner's answers (2 Dec): decide the passenger rule questions; villages must be reassignable by hand; a village hall
generates passengers at half the town hall; regions get an in-game representation; the hall's art comes from the
pakset session (`simutrans-custom-czech-pak128`).

Numbers come from the owner's save `FORK-CZR-VZ.sve` (2 Dec 2026): 167 cities, 5.65 M inhabitants, locality factor 1.
Inputs and scripts are in OneDrive `Games/Simutrans/docs/regions`.

## 1. How a passenger picks a destination today

`stadt_t::find_destination` has no in-town / out-of-town split. After the factory and tourist branches, it makes one
weighted pick over `target_cities` (every city, itself included), weighted by `weight_by_distance( population,
distance )`, about population / distance with locality 1. The in-town share is just the city's own weight:

| City | Population | In town | Same okres | Same kraj | Rest of the map |
|---|---:|---:|---:|---:|---:|
| Brno | 543,456 | 98 % | 0 % | 0 % | 2 % |
| Kladno | 128,952 | 80 % | 1 % | 6 % | 13 % |
| Praha 4 | 158,316 | 71 % | 20 % | 0 % | 9 % |
| Hranice | 44,262 | 68 % | 3 % | 1 % | 28 % |
| Benešov | 42,672 | 55 % | 4 % | 13 % | 28 % |
| Louny | 5,712 | 18 % | 0 % | 7 % | 76 % |
| Pelhřimov | 1,848 | 8 % | 0 % | 1 % | 91 % |

Small towns send most passengers across the country: Pelhřimov sends 8.4 % to Brno, 1,432 tiles away.

## 2. Regions have territory: the real borders

The owner's map is a scaled map of Česko, about 13 tiles per km. A single affine fit of the game cities to their real
towns misses by 3.9 km (median). The village placeholders (section 4) work as dense control points: 1,415 of the
1,476 match a real municipality or part of one by name near the affine position. A piecewise-affine warp over them
(Delaunay triangles, game cities added as control points) puts a held-out village within 0.55 km of its real place
(median; 90 % within 1.3 km, about 17 tiles). So the real okres and kraj borders from RÚIAN can be warped onto the map
accurately enough to draw, and to decide which region a town hall stands in.

Checked: 130 game cities share their name with a real town. Each was warped with its own point left out, and every
town hall landed in the okres of its real town (123 inside the control-point hull, 7 on the affine fallback). The
hand-written draft table in the appendix agrees with RÚIAN for all 130. The other 37 are the Praha districts, the
two cities named Jesenice and a few names spelled differently.

### Data
- `region_t`: id, parent, name, short code (`BN`, `PZ`, the codes the owner uses in stop names) and a label point.
  The tree is in `karte_t`. Its depth is free, with level names (Country, Region, Area) saved as labels. Branches may
  be uneven: Hlavní město Praha has one okres.
- Territory: the polygons of the leaf regions in tile coordinates, saved with the game. At load they are rasterized
  into a `uint16` region id per tile, kept in `karte_t` beside the map (13 M tiles on the owner's map, 26 MB, not in
  `planquadrat_t`). A tile outside every polygon (Slovakia and the other neighbours today) belongs to no region.
  Rotation rotates the polygons and the raster.
- `stadt_t::region`: by default the leaf region of the town hall's tile, recomputed when the territory is imported
  or the town hall moves. It can be set by hand, and a hand-set region is kept. Saved.

### Import
- `tools/regions/make_regions.py` (offline, run by Claude, not the owner) reads the RÚIAN polygons from the
  `administrative-maps` repo. Okres borders are dissolved from the municipalities (`obce.geojson` carries the okres;
  `okresy.geojson` has no shapes); kraj comes from the okres. The script reads the control points from a save export,
  warps the polygons, simplifies them to whole tiles, and writes `regions.tsv`. The file holds the tree, codes and
  label points, then the polygon rings.
- `-regions FILE.tsv` batch mode (dry run with a report, then `-saveas`) replaces the tree and territory and assigns
  the cities and villages. The report lists every city whose town hall falls in another okres than the real town of
  the same name: that is either a misplaced town hall or a border too close to call. Hand-set regions are kept.
- The export gains a `labels` key (position, owner, text, whether the road under it is unconnected), so the script
  can find the placeholders without a harness hack. The existing keys stay as they are.
- Slovakia and the other neighbours can be added later from their own polygon sources with the same file format.

## 3. Passenger rule (decided)

For city C, the other cities fall into rings, each excluding the one inside it: the rest of C's okres, the rest of
its kraj, the rest of its country, and the rest of the map.
1. The in-town share stays exactly as today: C's weight against all weights.
2. The out-of-town share is passed outward, ring by ring. Each ring takes `region_share` (50 %) of what is left,
   **times min(1, ring population ÷ C's population)**. The outermost non-empty ring takes the rest. A ring at least as
   big as C takes its full half. A smaller ring takes less, so a hamlet next door cannot absorb half of a big town's
   trips (owner question 1).
3. Empty rings (owner question 2):
   - An empty ring with a non-empty ring inside it gives its share to that inner ring, with that ring's population
     cap applied again. Hlavní město Praha has one okres, so its kraj share stays among the Praha districts.
   - An empty innermost ring (a city alone in its okres, 8 cities including Pelhřimov, Brno and Most) passes on
     outward. Keeping it in town would make Pelhřimov an island (8 → 54 % in town).
4. Within a ring, a city is picked by its stock weight (population, distance).

| City | In town | Same okres (now → new) | Same kraj | Rest |
|---|---:|---:|---:|---:|
| Benešov | 55 % | 4 → 22 % | 13 → 11 % | 28 → 11 % |
| Votice | 50 % | 4 → 25 % | 15 → 12 % | 31 → 12 % |
| Kolín | 63 % | 1 → 17 % | 13 → 10 % | 23 → 10 % |
| Říčany | 58 % | 0 → 16 % | 13 → 13 % | 28 → 13 % |
| Hranice | 68 % | 3 → 16 % | 1 → 8 % | 28 → 8 % |
| Louny | 18 % | 0 → 9 % | 7 → 37 % | 76 → 37 % |
| Mladá Vožice | 21 % | 0 → 11 % | 0 → 34 % | 79 → 34 % |
| Pelhřimov | 8 % | (alone) | 1 → 46 % | 91 → 46 % |
| Ledeč nad Sázavou | 22 % | 0 → 3 % | 0 → 9 % | 78 → 65 % |
| Praha 20 | 33 % | 41 → 50 % | (one okres) | 26 → 17 % |
| Praha 4 | 71 % | 20 → 22 % | (one okres) | 9 → 7 % |
| Kladno | 80 % | 1 → 5 % | 6 → 7 % | 13 → 7 % |
| Most | 81 % | (alone) | 2 → 9 % | 17 → 9 % |
| Brno | 98 % | (alone) | 0 → 0 % | 2 → 2 % |

Weighted by population: same okres 11 → 20 %, same kraj 7 → 6 %, farther 18 → 10 %. All shares are of all trips.
The table uses the draft okres of each city (appendix); the import will set it from the town hall's tile.

Scope and mechanics:
- Passengers and mail both go through `find_destination`. Factory commuters and tourists keep their stock branches.
  Return trips are unchanged.
- No regions, or `region_share = 0`, takes the stock path with the same `simrand` calls, so old saves and the
  existing scenarios stay byte-identical.
- Otherwise the pick has three stages: in town or out (stock sums), the ring, then a city in the ring. Each ring is
  its own `weighted_vector_tpl`. The ring shares are fixed per city and recomputed with the lists. Rescaling into one
  list could overflow `uint32`: with stock locality the total is about 1.4 × 10⁹.
- The ring lists are rebuilt wherever `recalc_target_cities` runs today, and in every city after an import, a region
  edit or a city reassignment.
- `region_share`: simuconf.tab, the Settings dialog, saved with the game. A simuconf.tab value wins at load, as for
  `station_far_reach`.

## 4. Villages

### Today
The owner marks villages with placeholder centres: a 1x1 road piece with no connection, owned by the public service
player, with a marker naming the village. The save has 1,476 of them in 136 of the 167 cities. About 20 names repeat
(Chrášťany 4×, Nová Ves 3×). Only 2 texts are not plain names ("jih: směr Dřínov, Odolena Voda",
"Předměřice nad Jizerou, u kostela").

### Model
- A village is a hall, a name and a city: `stadt_t::villages` holds {hall position, name}. Saved.
- Each building of a city belongs to one of its villages, or to the core, which is named after the city and centred
  on the town hall. The village is stored per building (`gebaeude_t`, saved from 122.19). A new building joins the
  nearest hall of its city. Converting the placeholders assigns every building of the city to its nearest hall once.
- **Reassigning** (owner): the hall's window has "Reassign buildings", which works like the city window's tool.
  - A click or drag over buildings moves them into this village. A building of another city also moves to this
    village's city, through the reassign-city code, with its target lists refreshed.
  - The tool marks the village's buildings with the ground frame while it is active.
  - The reassign-city tool used on a hall moves the whole village (hall and buildings) to that city.
  - Town halls stay where they are, as now.
- **Passengers** (owner): the hall is one of its city's `buildings`. It generates passengers and mail and receives
  visitors at half of the town hall's level. The effective level is `townhall level / 2`, at least 1, used for its
  weight in `buildings`, `step_passagiere`, and its passenger and mail levels. It follows the town hall when that is
  upgraded. The descriptor's level is ignored. Every town hall in the owner's game is level 25, so a hall counts as
  level 12, which is 4 passengers per visit against about 5 for an average city building.
  - Measured on the save: the 1,476 halls add 1.6 % to all passengers generated.
  - Cities that are mostly placeholders grow a lot. Tábor, Vizovice and Jičín have 4 buildings and 9-18 halls, so
    their traffic rises 1.3-2.6 times.
  - That is the intent, since the villages stand for the real places, but it is the effect to watch after the
    conversion.
- Names may repeat. A name may end in a code by hand, "Chrášťany [KO]" and "Chrášťany [PZ]", the owner's own
  stop-name convention, which the map and windows leave out and new stop names keep (owner, 3 Dec; until 122.22 the
  game added the okres code to repeated names itself, now it wrote them in once: villages.md).

### What the game does with them
- Default names of new stops use the village: "Neveklov …" instead of "Benešov …". Existing names do not change.
- The map shows village names like city names, smaller.
- The building info window and tooltip say "Neveklov (Benešov)".
- The city window lists the villages with their building count, and a click jumps to the hall.
- The hall's window shows the name (editable), city, okres and buildings, with buttons for "Reassign buildings" and
  "Remove village". Removing a village puts its buildings with the nearest other hall.

### The object
- A new building type `village_hall = 40` (makeobj `type=villagehall`, 1x1, climates and dates as usual). It cannot be
  `townhall`: `has_townhall` and the upgrade would take it for the city's hall. The flag byte is full and 8-32 are the
  old station types. A stock exe logs "unknown subtype" and ignores it.
- Variants: up to three objects (older, post-war from 1950, renovated from about 1995). A hall takes one of those
  available that year in its climate, at random, seeded by its position. The hall's window cycles through them by hand.
- Layout: 1x1, 4 layouts × summer/snow. Layout 0 faces south (+y), 1 east, 2 north, 3 west. The tool and the
  conversion face the first neighbour with a road in that order, else layout 0.
- Art in progress (2 Dec): provisional names VZ-VillageHalls-Stary (1800), -Povalecny (1950) and -Renovovany (1995)
  in VZ-VillageHalls-city.pak, needs_ground=1, until the owner picks on the comparison page. The sheets are 128×1024,
  row = season × 4 + layout. Today's fork makeobj rejects `type=villagehall` as obsolete, so the pakset holds that
  group until the key is on origin/main.
- The real art is requested from the pakset session (`simutrans-custom-czech-pak128`, built with the fork makeobj).
  Placeholder art in `tools/fork-villages` is used for the tests until it arrives.
- The "Village hall" tool (public service tools; anyone in a single player game) places a hall on a free tile and
  asks for the name. The city is the city of the nearest building.

### Converting the placeholders
`-villages convert` (dry run and report, then `-saveas`): for each public service marker on an unconnected road piece
with nothing else on the tile, it removes the road and the marker, builds a hall there named from the marker, and
assigns buildings. Texts with a colon or comma, and tiles that cannot take the hall, are kept and reported. Running it
again converts only what is left.

## 5. Regions in the game

- **Borders on the map**: a display option (Display settings, with a key) with a level (kraj or okres). It draws a
  line along the tile edges where the region changes, in the region's colour, on the ground under the objects, like
  the coverage frames. The cost is one comparison with two neighbours per visible tile.
- **Names on the map**: with borders shown, the region names are drawn at their label points (from the import), in a
  larger box than city names.
- **Ground info**: the tile tooltip and the ground info window say "okres Benešov, Středočeský kraj".
- **Minimap**: a "Regions" mode colours each tile by its region at the chosen level and draws the borders.
- **City window**: the region path "Česko › Středočeský kraj › Benešov" (a button sets it by hand), and the line
  "Destinations: in town 55 %, okres 22 %, kraj 11 %, elsewhere 11 %", computed from the ring shares.
- **City list**: a region filter and a Region column.
- **Regions window** (opened from the city list and the city window): the tree with population, cities and villages
  per region. It renames nodes and edits codes; a row jumps to the label point and a city row opens the city.

## 6. Save format and tests

- Savegame 122.19:
  - `karte_t`: the region tree, level names and leaf polygons.
  - `stadt_t`: region (and whether it was set by hand) and villages.
  - `gebaeude_t`: village index of a city building.
  - `region_share`.
  Older saves load with no regions and no villages. `-saveversion 0.122.0` drops all of it; a hall then becomes an
  unknown object, so the downgrade converts halls back to placeholder road pieces with markers.
- Scenarios:
  - `regions_share`: eight towns in two okresy and two kraje. Destination counts per ring match the rule within a
    tolerance, including the saturation factor, the empty middle ring and the lone city.
  - With no regions, the existing scenarios stay byte-identical.
  - `regions_territory`: a small polygon file; the tile raster, town hall assignment, rotation and save/load.
  - `villages`: conversion of placeholders, nearest-hall assignment, reassign by click and drag (also across cities),
    the hall's passenger level following a town hall upgrade, duplicate names with codes, default stop names,
    rotation and save/load.

## 7. Order of work

1. Regions core: tree, territory raster, city region, passenger rule, `region_share`, saving, `-regions` import with
   the script, and the export's `labels` key. Scenarios first.
2. Regions display: borders and names on the map, minimap mode, ground info, city window, city list, Regions window.
3. Villages: type and makeobj key (pushed early so the pakset session can build), conversion, per-building village,
   reassign tool, passenger level, names, windows, stop names.
4. In the owner's game: import regions, convert the placeholders, check the report with him, and install on the Mac.

## Appendix: draft okres of each city (used for the table in section 3)

The import replaces this with the okres of each town hall's tile, and its report shows where they differ.

| Kraj | Okres | Cities |
|---|---|---|
| Hlavní město Praha | Praha | Praha 1-22 |
| Středočeský kraj | Praha-západ | Černošice, Jílové u Prahy, Jesenice (by Praha), Mníšek pod Brdy, Hostivice, Roztoky |
| Středočeský kraj | Praha-východ | Brandýs nad Labem - Stará Boleslav, Říčany |
| Středočeský kraj | Mělník | Neratovice, Kralupy nad Vltavou, Mělník, Mšeno |
| Středočeský kraj | Nymburk | Lysá nad Labem, Poděbrady, Sadská, Nymburk, Městec Králové |
| Středočeský kraj | Kolín | Český Brod, Kolín, Pečky, Kouřim, Týnec nad Labem |
| Středočeský kraj | Benešov | Benešov, Týnec nad Sázavou, Votice, Sázava, Vlašim |
| Středočeský kraj | Beroun | Beroun, Hořovice |
| Středočeský kraj | Kladno | Kladno, Slaný, Unhošť, Velvary |
| Středočeský kraj | Příbram | Příbram, Dobříš, Sedlčany, Rožmitál pod Třemšínem, Březnice |
| Středočeský kraj | Kutná Hora | Kutná Hora, Uhlířské Janovice, Čáslav, Zruč nad Sázavou |
| Středočeský kraj | Mladá Boleslav | Mladá Boleslav, Mnichovo Hradiště, Benátky nad Jizerou, Bělá pod Bezdězem |
| Středočeský kraj | Rakovník | Nové Strašecí, Rakovník, Jesenice (Rakovník), Křivoklát |
| Pardubický kraj | Pardubice | Pardubice, Lázně Bohdaneč |
| Pardubický kraj | Ústí nad Orlicí | Česká Třebová |
| Královéhradecký kraj | Hradec Králové | Hradec Králové, Chlumec nad Cidlinou |
| Královéhradecký kraj | Jičín | Kopidlno, Jičín, Sobotka |
| Jihomoravský kraj | Brno-město | Brno |
| Jihomoravský kraj | Vyškov | Vyškov, Slavkov u Brna, Bučovice, Ivanovice na Hané |
| Jihomoravský kraj | Hodonín | Kyjov, Bzenec, Veselí nad Moravou |
| Jihomoravský kraj | Břeclav | Hustopeče |
| Moravskoslezský kraj | Ostrava-město | Ostrava, Vratimov |
| Moravskoslezský kraj | Karviná | Bohumín, Havířov, Orlová, Karviná, Český Těšín |
| Moravskoslezský kraj | Frýdek-Místek | Frýdek-Místek, Třinec, Jablunkov, Frýdlant nad Ostravicí |
| Moravskoslezský kraj | Opava | Opava, Vítkov, Kravaře, Hlučín |
| Moravskoslezský kraj | Nový Jičín | Nový Jičín, Kopřivnice, Příbor, Studénka, Bílovec, Fulnek, Odry, Frenštát pod Radhoštěm |
| Moravskoslezský kraj | Bruntál | Krnov, Bruntál, Horní Benešov |
| Olomoucký kraj | Přerov | Hranice, Přerov, Lipník nad Bečvou, Kojetín |
| Olomoucký kraj | Olomouc | Olomouc, Moravský Beroun |
| Olomoucký kraj | Prostějov | Prostějov, Němčice nad Hanou |
| Zlínský kraj | Vsetín | Valašské Meziříčí, Vsetín, Horní Lideč |
| Zlínský kraj | Zlín | Zlín, Luhačovice, Napajedla, Vizovice, Valašské Klobouky |
| Zlínský kraj | Uherské Hradiště | Uherský Ostroh, Staré Město, Uherské Hradiště, Uherský Brod, Bojkovice |
| Zlínský kraj | Kroměříž | Chropyně, Holešov, Bystřice pod Hostýnem, Hulín, Kroměříž, Morkovice-Slížany |
| Liberecký kraj | Česká Lípa | Doksy, Mimoň |
| Liberecký kraj | Liberec | Český Dub |
| Liberecký kraj | Semily | Turnov |
| Ústecký kraj | Litoměřice | Roudnice nad Labem, Štětí |
| Ústecký kraj | Louny | Louny, Postoloprty, Žatec |
| Ústecký kraj | Chomutov | Chomutov, Jirkov |
| Ústecký kraj | Most | Most |
| Plzeňský kraj | Plzeň-sever | Kralovice |
| Plzeňský kraj | Rokycany | Zbiroh, Rokycany |
| Jihočeský kraj | Písek | Mirotice, Milevsko, Mirovice |
| Jihočeský kraj | Tábor | Mladá Vožice, Soběslav, Sezimovo Ústí, Tábor |
| Kraj Vysočina | Havlíčkův Brod | Ledeč nad Sázavou, Golčův Jeníkov |
| Kraj Vysočina | Pelhřimov | Pelhřimov |
