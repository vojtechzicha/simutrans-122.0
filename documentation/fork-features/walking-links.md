# Walking links between stops (fork feature, savegame 122.25)

The owner, 11–12 Dec 2026 (Pečky: the station, "Pečky, žel.st." and "Pečky, Palackého" are one terminal with a free
change). A walking link joins two stops, so passengers change between them on foot, without a merged "A / B" stop or a
"Pěší přesun" bus. Design, proof and measurements: `documentation/fork-walking-links-plan.md`.

## Behaviour

- A link has a **cost** in the route search's units (a ride costs 8 for the wait and 1 per stop): **0** the two stops
  are one place, as a merged stop; **1–7** a walk worth as many stops; **8** a walk worth one more change; **No walk**
  (255) blocks the automatic link of the pair.
- **Links by hand** (`haltestelle_t::hand_links`, saved, both stops hold the link) of any cost and distance.
- **Automatic links** (`add_automatic_walks`, in `rebuild_connections`, not saved): passenger stops of the same owner or
  public, tiles at most `walk_link_distance` apart (settings_t, saved 122.25, simuconf.tab, Settings > Routing, default
  0 = off), both with a line or lineless convoy and one with a schedule the other lacks; cost 8. A link by hand for the
  pair wins, "No walk" included.
- **0 links** make groups (`walk_group`, `rebuild_walk_groups`, from the links by hand; transitive). For every goods
  category both stops take, the group is one place: the search's start and end stops are widened by their groups, a stop
  reached at a weight gives that weight to its group (`relax_static`/`relax_resumable` with `WALK_ZERO`), and the first
  member taken from the queue expands the whole group. A ride to any member arrives for a house only another member
  covers (`reaches_target`).
- **Costed walks** (`walks`: by hand 1–8 and automatic) are edges of the search. By hand they carry passengers and mail,
  automatic ones passengers. Two costed walks never follow each other (`last_costly`); a walk does not count as one of
  `max_transfers` (`walks` counter). An automatic walk never makes a new passenger's trip alone (`auto_walk`, `rode`);
  a walk by hand may (counted as walked: the trips that rode only a walking bus).
- **Where passengers wait**: each stop keeps its own waiting list. `search_route` returns where the first ride boards
  (`board`, also the return ware's ziel, where `simcity.cc` starts them); `search_route_resumable` returns it too, and
  `liefere_an`, `reroute_goods` and the returning passengers in `fetch_goods` hand a packet that must walk to that stop
  (`take_walker`, route kept); a packet whose route is a walk to its destination has arrived. `starte_mit_route` hands a
  route that boards at a group member there (freight from `simfab.cc`), and delivers a ROUTE_WALK packet to a factory
  that a group member covers. The return trip of a passenger whose forward trip ends with a walk is searched from its
  stop (`simcity.cc`, `return_board`). A packet that walked away while a vehicle loaded leaves its empty entry without a
  next stop: the next passenger to the same destination joins empty entries (stock), and took over a next stop only the
  other stop serves (2-4 stranded packets an hour in the owner's game with automatic links, found by `checkwaiting`).
- Stops with links count as transfer stops for the categories they walk for; connected components join over links.
- **Exact search** (all routes, links or not): `search_route` no longer closes a stop it first meets at no better weight
  than the best destination so far; stock lost a cheaper way to it found later (7 of 398 local test trips got a worse
  route or none). `max_hops` counts the stops met, not every improvement of one (with the stops left open the
  improvements used the budget up: 5 of 3,000 local trips got worse before this). Start stops start at weight 1
  (stock's 65535 wrapped to the first ride's weight − 1, which a 0 walk would break); the queue key adds
  `walk_key_bound`, min(9, the group's cheapest costed walk), so it stays a lower bound.
- A change of links or of `walk_link_distance` bumps the schedule counter: every stop reconnects and reroutes.
- **Split off** (`haltestelle_t::split_off`): the clicked tile of a stop and its touching tiles (also diagonally) of the
  same kind (rail and tram, road, water, air; a tile without a way takes its building's waytype, else goes with any)
  become a new stop, 0-linked to the old one; further clicks of the same tool use add to that stop. Its name is the
  matching part of an "A / B" name (rail: the part with track numbers `<...>` or without a comma outside brackets;
  others: the first "Town, Stop" part), the rest stays the old stop's; a name without " / " gets a new stop name. The name
  goes on a tile without a marker if there is one (a marker's text is the name of a stop on its tile). The lines and
  lineless convoys of the moved tiles are registered at the new stop. Refused: a tile of another stop, all the tiles.
- Removing a stop removes its links from the other stops; merging moves the merged stop's links by hand to the one kept.

## Interface

Stop window, tab **Walking** (`gui_walk_links_t` in `gui/halt_info.cc`): **Split off** (tool, pressed while active),
**Link to stop** (tool: click another stop; the link gets the cost of "Walk of a new link"), then a row per link: a
position button, the stop, distance in tiles, by hand or automatic, the cost (0–8 field, "No walk", or 8 for automatic),
**Remove link** (by hand) or **No walk** (automatic). One general tool, `tool_walk_link_t` (`TOOL_WALK_LINK`):
`p<stop>,<cost>` pick, `x<stop>` split, `s<a>,<b>,<cost>` set, `r<a>,<b>` remove; same rights as renaming.

## Saved

Savegame 122.25: per stop the links by hand (other stop's id, cost); settings `walk_link_distance`. Older saves load
without links; saving as 0.122.24 or older drops them. Export: `stops[].walk_links` [{halt_id, cost, auto}], settings
`walk_link_distance`.

## Tested

Headless only (the window drawn and clicked in the harness, not on the Mac screen).

Scenarios `walk_links_route` (0, 4, automatic, distance, No walk), `walk_links_flow` (60 passengers ride, walk and ride
on; save/load; 0.122.24; merged equals linked), `walk_links_split` (Split off of a merged "P [R1] <01> / Pečky, Q"),
`walk_links_gui` (the tool's pick and split, the Walking tab drawn, its button clicked on and off), `route_exact` (a
network where the stock early close picks a route of 30 over one of 28; fails with that line put back).
Harness: `walklink`, `walkdist`, `split`, `walktool`, `expect_walkpick`, `framesnap walk:X:Y`, `checkwaiting`,
`checkresumable`, `checkstatic`, `routefile`, `paxroute`/`expect_paxroute`, `paxreroute`/`expect_paxreroute`, `paxto`,
`expect_paxleft`, `expect_transported`, `expect_haltname`, `routebench`, `reconnect`, `maxhops`, `signs`, `waiting`.

On a copy of the owner's save of 11 Dec, against the same build without the feature (main 5d0dce4, measurement patch:
route weight and `routebench`), the same 3,000 local and 600 regional trips, no links, `max_hops` 2000: never worse;
local 28 better (17 found where there was none), regional 100 better (81 found; no route 85 -> 4); the time per search
the same (17 against 19 µs, 107 against 123 µs, noise). Pečky split into the station (44 tiles), "Pečky, žel.st." (6) and
Palackého (2, named by its marker "Pečky, Palackého [S]"): 1,500 trips from near Pečky and 1,500 to it all have the same
weight before and after; with automatic links within 3 tiles 306 of them better, none worse. Line 675 then signs
"Pečky, žel.st." from Kolín (before "Pečky, Tona"), "žel.st." at Palackého and "Kolín, nádraží" leaving žel.st. (before
"Tona"). `checkwaiting` after 1-2 game hours, no links, automatic within 3, Pečky split: 0 stranded of about 60,000.
`routebench` (3,000 local, 600 regional; two runs alike), µs per search and no route: no links 11 / 75 µs, 15 / 4;
automatic within 2: 13 / 87 µs, 11 / 4; within 3: 14 / 94 µs, 11 / 6; within 4: 14 / 97 µs, 8 / 4; within 4 and
`max_hops` 8000: 15 / 120 µs, 8 / 0.
