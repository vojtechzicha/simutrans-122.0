# Roundabouts: circles of waiting buses move up (fork feature, no save change)

## The lock

A roundabout in Simutrans is a ring of road tiles with one-way signs (pak128.cs `RoundAbout`, `RoundAbout_Zn`) on its
corners. The tiles where the arms join the ring are junctions, and a road vehicle never stops on a junction
(`road_vehicle_t::can_enter_tile_lane`, "do not block intersections": it looks through up to four junction tiles and
needs the tile after them free). So the only places to stand on a 3x3 ring are its four corners (12 tiles on a 5x5, 20
on a 7x7), and a bus coming in from an arm never gives way to the buses on the ring. When every standing place holds a
bus that goes on past the next exit, each waits for the next one for ever. The stock rule "the vehicle after the
junction can move, so assume it will" recurses into the next one and gives up after 8.

Found on 2026-12-20 in the owner's game: about 100 buses stood at Praha, Jižní Město behind four on the corners of
the 3x3 rondel at 2643-2645,2167-2169 (lines 126, 183, 136, PID 382). Deleting one freed everything within 15 minutes.
The map has about 660 such 3x3 rondels (2973 roundabout sign tiles).

What the layout tests showed (six two-stop lines through one 4-arm junction, all buses starting at once, stock rules):
the one-way 3x3 locked within an hour at 3 buses a line (not at 1-2 in 20 hours), the 5x5 at 4, the 7x7 at 6; a bigger
ring only raises the number of buses that must meet on it. A plain crossroads, a 2x2 two-way square and the 3x3 ring
without its one-way signs never locked at up to 10 a line.

## The rule

A leading road vehicle that cannot go on may still go when (`circle_move` in `can_enter_tile_lane`, then
`road_vehicle_t::waits_in_circle`):
- its next tile is a free junction with no traffic light and no rail crossing,
- the vehicle in its way stands on the very next tile after that junction, a plain tile (two directions only, no
  crossing, no traffic light), and
- following the vehicles in the way, each to the one in its own way at its last try (`overtaker_t::get_blocked_by`,
  still listed on its tile, as in the deadlock warning), comes back to its own convoy within 64 steps, every one of
  them a convoy in `WAITING_FOR_CLEARANCE*` or a standing city car.

Then the vehicles wait for each other in a closed circle, and one of them going first is the only way out: it drives
onto the junction, the bus behind it moves into its place, and so on round the circle, until the first one can leave
the junction. A chain into a circle it is not part of (a bus queued behind a locked ring), a chain to a loading bus, a
moving vehicle or a blocked exit never lets it go. Long buses take part too: when the front moves a tile, every section
does. City cars never start it themselves, but may be links of the circle.

A bus that fails to leave its bay clears its stored blocker (it was left from an earlier try).

Not saved: the blockers are rebuilt within a retry after loading. Network games: no random numbers, the same order of
steps; the stored blockers are pointers checked against the objects on their tiles, so a vehicle deleted and another
created at the same address on the same tile within one retry could in theory differ between clients.

## Tested

Scenarios (all fail on the build before, pass with the rule): `roundabout_circle_3x3`, `roundabout_circle_5x5`,
`roundabout_long_mix` (24 m Solaris buses), `roundabout_blocked_exit` (a stop waiting for a full load right after the
south junction), `roundabout_uneven` (12 buses on two lines, 2 on the others: no line starves). Layouts in
`tests/layouts/roundabout_3x3.inc` and `roundabout_5x5.inc`.

Burst tests in a scratch copy, 600 minutes, total stops before -> after: 3x3 at 3/6/10 buses a line 25/30/52 ->
1002/835/805; 5x5 at 4/6/10 89/60/58 -> 1213/831/686; 7x7 at 6/10 locked -> 1061/719; a traffic light on one junction
25 -> 672; a plain crossroads and a 5x5 at 3 a line unchanged (the rule never fired). Rings at high traffic carry fewer
buses than a plain crossroads (about 800 against 1700 at 6-10 a line), but they keep moving.

The owner's save of 2026-12-20 18:20 (the Jižní Město lock): the circle frees itself within 15 game minutes, then
8 hours with no circle there. autosave01 of that day, 6 hours: no waiting circle anywhere on the map; two game hours run
as fast as on the build before (100.6 s against 101.3 s).

Reviewed by Codex (two rounds). Its points taken: no traffic lights or crossings, one junction then a plain tile (a
straight way through a T with the side road on the left is no "intersection" for the stock check, so the plain tile is
checked by its directions), the stale blocker of a bus in a bay. Answered by tests: long buses, a blocked exit, uneven
traffic.
