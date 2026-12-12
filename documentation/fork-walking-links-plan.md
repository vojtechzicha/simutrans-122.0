# Walking links between stops (plan, 12 Dec 2026)

Built the same day on branch `walking-links`: `documentation/fork-features/walking-links.md` describes what the game
does now. Not built from this plan: marking the linked stops on the map while the window is open, the viewer's list of
the links (the export has them).

The owner, 11–12 Dec 2026: one terminal is often several real stops with a free change between them (Pečky: the
station, the bus stands "Pečky, žel.st." and "Pečky, Palackého"). Today the only way to give them a free change is to
merge them into one stop named "A / B / C", which breaks signs, platform cards and loading when a line calls at two
of the parts (lines 675 and 678 at Pečky read the second call as "back at the start"). His other workaround is 74
lineless "Pěší přesun" buses. He wants walking links with three levels: **0** for the stops merged today (a change as
free as now), **a middle value**, and **automatic links between neighbouring stops that cost a change**. The order of
work he set: design, prove, present, then implement.

## The link

A walking link joins two stops of the same owner (or a public stop). Its cost is a number from 0 to 8 in the route
search's own units:

| cost | meaning |
|---|---|
| 0 | the two stops are one place for routing: same as a merged stop today |
| 1–7 | a short walk; each point is worth one stop of riding |
| 8 | a walk worth one more change (the walking bus cost 9 and one of `max_transfers`) |
| No walk | blocks the automatic link of this pair |

Why 8: a change at a merged stop costs the next ride's wait, 8 (`WEIGHT_WAIT`); every stop ridden costs 1. A walk of 8
makes the change cost twice that, as if one more change were made. Nothing walks above that.

Kinds:
- **Links by hand** (saved): any cost 0–8, any distance, any two stops.
- **Automatic links** (not saved, recomputed): two passenger stops whose tiles are at most `walk_link_distance` tiles
  apart (setting, 0 = off), cost 8, passengers only, and only where one stop has a line or lineless convoy the other
  lacks (two stops of the same lines, e.g. both directions of a street, get no link). A link by hand for the same pair
  wins, including "No walk".

Rules of use:
- A **0 link** makes a group: everything one stop of the group reaches, all of them reach at the same weight, for every
  kind of cargo both stops take (passengers, mail, goods), as in a merged stop. A walk-only trip within a group is a walk
  (`ROUTE_WALK`), as today.
- A **costed link by hand** carries passengers and mail. A trip that is only that walk counts as walked (today such a trip
  rides the walking bus).
- An **automatic link** only helps a journey: a trip made of nothing but automatic walking is not a route (otherwise short
  bus trips between neighbours would turn into walks and the statistics would shift).
- Two costed walks never follow each other (0 links may be on either side). A walk does not use up one of
  `max_transfers`.

## Who walks and where they wait

Each stop keeps its own waiting passengers, boards and capacity. A route says where the passenger boards:
- at the start: the passenger is put straight at the stop where the route boards (a house near the station whose best
  trip is the bus from Palackého starts its wait at Palackého);
- at a change: the passenger gets off where the ride ends and, at the next routing (on arrival, as today), walks at once
  into the waiting list of the stop where the next ride boards; the walk takes no game time;
- at the end: a passenger who gets off at a stop linked to a stop covering the destination has arrived.

In a merged stop a passenger takes the first vehicle to their next stop from any part. With 0-linked stops they wait
at one part, the one with the cheapest ride; on a tie the stop where they already are.

## Engine changes (simhalt.cc)

1. **Exact search** (`search_route`): the stock search closes a stop for good when it first reaches it at a weight no better
   than the best destination found so far, so a cheaper way to that stop found later is lost. Proof below: today 7 of 398
   local test trips get a worse route or none. Fix: such a stop stays open. Applied to every route search, links or not.
2. **Groups**: when a search reaches a stop with a weight, it sets every stop of its 0-group to the same weight
   (`walked`, parent the stop reached); only destinations among them are queued. When one member is taken from the queue,
   all members with that weight are expanded and closed together. Start and end stops are widened by their groups.
3. **Costed walks** are relaxed like rides, with the extra rules above. The queue key of a stop with costed walks uses
   min(9, its cheapest walk) instead of 9, so the bound stays exact.
4. **Bookkeeping**: start stops get weight 1 instead of the 65535 trick (a 0 walk from a start would wrap); a walk counter
   per node so `max_transfers` counts rides only; `depth` stays the chain length for back-tracking.
5. **Where to board**: both searches return the stop where the passenger boards (the last stop of the walks before the
   first ride). Every place that routes cargo moves it there: `liefere_an`, `starte_mit_route`, `reroute_goods`, the
   returning passengers in `fetch_goods`, passenger generation in `simcity.cc` (forward and return trip). A pure walk to
   the destination counts as arrived (walked for new passengers).
6. **Arrival**: "did we arrive" also asks the stop's 0-group (a ride to Palackého arrives for a house only the station
   covers).
7. **Transfer stops and components**: a stop with any link counts as a transfer stop for the linked categories;
   connected components join over links (else the search would skip start stops).
8. **Rebuilding**: links change → both stops' connections and the schedule counter (`set_schedule_counter`), so every
   stop reroutes. Automatic links are recomputed when stops are built, removed, merged, change their lines, or the
   setting changes.

The resumable search (`search_route_resumable`, used for changes and rerouting) is a plain Dijkstra and gets 2–5 the
same way.

## Saved data and settings

- Savegame 122.25: each stop writes its links by hand (other stop's id, cost or No walk). Older saves load without links;
  saving as an older version drops them.
- `walk_link_distance` (settings_t, saved 122.25, simuconf.tab, Settings > Routing), default 0.
- Network games: links change only through a tool, so all clients apply them in step.
- `max_hops` (existing setting, the owner's game 2000): see the measurements; 8000 finds the last few far routes.

## Interface

- Stop window, a **Walking** tab: the links (stop, distance in tiles, cost, by hand or automatic), a cost field
  (0–8, No walk), Remove link; **Link to stop** picks the other stop on the map (a general tool like Move name).
- **Split off** (stop window): click a tile; it and the touching tiles of the same kind (rail, road, …) become a new stop,
  named by the matching part of an "A / B" name (the rest stays the old name), joined to the old stop by a 0 link. This
  is how the 729 composite stops become linked stops one by one, when the owner wants.
- Turning a "Pěší přesun" bus into links stays a manual step (Link to stop, then withdraw the bus).
- Export: `stops[].walk_links` [{halt_id, cost, auto}]; the viewer lists them.

## Proof

Method (scripts in `tools/walk-links/`; numbers from the owner's save of 11 Dec):
the game's network of 13,935 stops was rebuilt from the export with a port of `rebuild_connections` (13,931 stops give
exactly the game's connections; 2 ferry piers and 2 stale stops differ), then `search_route` was ported line by line,
quirks included, and checked against a plain shortest-path search. Trips: a random stop and a random stop within 150
tiles (local) or 600 tiles (regional).

**Today's search**: 7 of 398 local and 18 of 80 regional trips get a worse route than the best one, 6 and 15 of them no
route at all: the cap of `max_hops` = 2000 queued stops (and the early close of item 1).

**0 links equal merged stops**: all 729 composite stops split into 2,705 parts by touching tiles of one kind, 0-linked:

| | local (398) | regional (80) |
|---|---|---|
| route weight = best possible | 398 | 80 |
| same as the merged stop | 397, 1 better | 80 |
| worse than today (no cap) | 0 | 0 |
| stops popped per search, today / with groups | 74 / 86 | 526 / 549 |
| worse than today with the cap of 2000 | 2 | 4 |

The one better trip: a line that calls at two parts of a merged stop loses routes in the merged stop (the second call
resets it); split, the parts keep them. Without groups (0 walks as plain edges), the search pops 297 stops (4×) and,
without the fix of item 1, returned worse routes than merged in 5 of 240 trips.

**"Pěší přesun" buses as links**: the 74 buses removed, their stops linked by hand; 240 trips from their stops:

| cost | better | worse | fewer rides | walk-only trips |
|---|---|---|---|---|
| 0 | 147 (6.8 less) | 0 | 88 | 0 |
| 2 | 115 (6.2 less) | 0 | 87 | 4 |
| 4 | 100 (4.9 less) | 0 | 87 | 4 |
| 8 | 79 (1.4 less) | 0 | 76 | 4 |

The walk-only trips are those that today ride only the walking bus (Planá nad Lužnicí náměstí – station): walked.

**Automatic links** (cost 8, with the filter), 320 local trips:

| distance | links | stops with a link (not a transfer stop before) | better | worse | popped per search (today 43) |
|---|---|---|---|---|---|
| 2 | 1,198 | 1,928 (901) | 23 | 0 | 74 |
| 3 | 3,319 | 4,150 (2,103) | 48 | 0 | 93 |
| 4 | 5,544 | 5,534 (2,905) | 73 | 0 | 103 |
| 6 | 9,414 | 6,789 (3,738) | 96 | 0 | 115 |

Their stops are 2–28 tiles apart, half within 5. Searches with automatic links do 1.7–2.7× more work; the time it costs is
measured in the game itself before a distance is recommended.

**All together** (composites split with 0, buses as links of 4, automatic within 4): better for 75 of 398 local and 29
of 80 regional trips, worse for none without the cap, for 8 and 9 with the cap of 2000; 1.5× the work.

**Pečky** split in three (station; žel.st. with its stands and parking; Palackého with its parking), all 0: train
passengers for Kolín go by train (13), for Poděbrady by the bus from žel.st. (17); Palackého is used by trips along
675/678 beyond it. A cost of 2–3 on the Palackého links keeps people from walking there for a 2-stop saving.

## Measured in the game (built)

`routebench` on a copy of the owner's save of 11 Dec (3,000 searches to a stop within 150 tiles, 600 within 600), after
the fix that counts each stop once against `max_hops`:

| | local: µs, no route | regional: µs, no route |
|---|---|---|
| main without walking links (5d0dce4), `max_hops` 2000 | 19, 32 | 123, 85 |
| this build, no links | 11–17, 15 | 75–107, 4 |
| automatic within 2 | 13, 11 | 87, 4 |
| automatic within 3 | 14, 11 | 94, 6 |
| automatic within 4 | 14, 8 | 97, 4 |
| automatic within 4, `max_hops` 8000 | 15, 8 | 120, 0 |

Trip by trip against main (same trips, no links): never worse, 28 of 3,000 local and 100 of 600 regional better. The
first build of the exact search counted every improvement against `max_hops` and was worse for 5 local trips; counting
each stop once fixed that. `max_hops` 8000 is no longer needed for the walking links; it still finds the last few far
routes.

## Tests

Written: `walk_links_route`, `walk_links_flow`, `walk_links_split`, `walk_links_gui`, `route_exact` (see
`documentation/fork-features/walking-links.md`). Not written: freight to a factory over a 0 link and mail over a costed
link (the code paths are shared with passengers but untested), a stop of two owners.
