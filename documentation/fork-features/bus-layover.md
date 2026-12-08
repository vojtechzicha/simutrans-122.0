# Bus layover (fork feature, savegame 122.12)

A place for timetabled buses to wait for their departure without blocking the lane or using a stop
position: exit stop (All off) -> layover (Hold with its own interval/offset) -> start stop. Road
schedules may use the Hold stop type (`schedule_t::allows_hold`; coupling has its own
`allows_coupling`, still rail only). Hold at an ordinary stop is the curbside layover: the bus stands
in the lane and others pass it (passing standing buses, only while LOADING/ROUTING_1/NO_ROUTE).
- Layover tile: a road stop building with the building flag `layover=1|2|3` (makeobj key, flag bits
  16|32, `building_desc_t::get_layover_kind`; enables nothing, so no passengers wait there; a stock
  exe ignores the bits). 1 = one side: through road, both bays beside one lane (4 layouts, 0 = N-S bays
  east, 1 = E-W north, 2 = N-S west, 3 = E-W south, rotation-consistent; the build tool picks the side
  without a road next to it, building it again on its tile flips it). 2 = both sides: one bay beside
  each lane, a bus takes the one on its driving side first and the one beyond the other lane only when
  that is taken, so a one-way loop of them still holds two buses per tile (2 layouts). 3 = dead end: two bays either
  side of the road (4 layouts as a terminal stop). Bay centres in tiles from the road centre line
  (`convoi_t::get_bay_offset`): 0.275/0.415, ±0.40, ±0.25; the bus image sits 0.135 right of its
  direction and 0.045 further north-west (measured on pak128.cs buses; in game within 0.02). Art: pakset repo
  `station-road/odstavne-stani` (`VZ-Stations-BusLayover-{OneSide,BothSides,DeadEnd}`).
- Each tile has two bays; owners are in `convoi_t::layover_bays` (keyed by position, rebuilt after
  loading and rotation by `restore_layover_bays`), each bus holds a record (`layover_pos`, `_bay`,
  `_phase`, `_since`, saved 122.12). Only a bus whose route ends on a layover tile uses bays. One whose
  sections together are at most a tile long (`get_bay_tiles_needed` 1, the real lengths; `get_tile_length`
  counts the last section as at least half a tile, which kept the 9+5 SOR NB 18 out of the bays while the
  8+6 Streetway fitted) takes a bay of one tile; see below for longer ones. An articulated bus of one tile (pak128.cs:
  two sections of 7 or 8, or 9+5) is drawn as a whole, centred in the bay: every section moves by the same steps
  (`road_vehicle_t::get_screen_offset`), and `is_off_lane` holds for all of its vehicles while the front
  is in the bay. Before (2026-10-18) each section was moved to the middle on its own, so they overlapped. Ordinary stop reservations and choose
  signs never use layover tiles (`haltestelle_t::is_reservable` etc., `road_vehicle_t::choose_route`).
- Choice (`plan_layover`, after `drive_to`): the scheduled tile if a bay is free, else the nearest
  layover tile of the waiting area with a free bay and a way on to the next stop (route replaced;
  not with waypoints on the way). The waiting area (`get_layover_group`) is every layover tile of the
  owner's stops reached over road tiles that are layover tiles or next to one (the junctions of a
  cluster), so rows of bays that became separate stops still count as one. Layover tiles of the same
  stops beyond the waiting area (rows of bays round a stop with plain road between them) are candidates
  too (`find_other_layover`), if no bus waits longer in front of their own waiting area; the queue stays
  per waiting area, so no bus waits behind one it cannot see. Before (2026-10-21, Ostrava, Hrabůvka,
  Poliklinika: four layover tiles in three areas) a bus queued at its full tile beside free bays. No bay: QUEUED, the bus
  drives on and stops before the first layover tile or junction next to one (`layover_gate` from
  `road_vehicle_t::can_enter_tile`), joining the queue there (`layover_since`, first come first
  served); the first in the queue takes a freed bay, on another tile by changing the route after the
  next tile, also when that way turns in the dead-end tile in front of the gate (every way out of a dead end turns in
  it, `find_other_layover`; before 2026-12-08 that counted as turning round behind the bus, so at Tábor, aut.nádraží a
  bus queued in front of the full dead-end tile 2785,3015 could not reach the stop's eight other tiles; scenario
  `layover_gate_dead_end`). A bus set down in a stand bay chooses its bay as it pulls out, and with none free waits in
  its stand (`stand-bays.md`). 30 calendar minutes there: one warning. Convoy window "Waiting for a free layover bay at X".
  On a one-side or both-sides tile along a main road the queued bus waits in that road's lane, so more
  buses than bays there hold up the traffic behind them; a cluster on a side road keeps them off it.
- Waypoints on the way to the layover (2026-12-03, Pelhřimov: PHD 350410 from the bus station over three waypoints to
  a Hold at ICOM): the bus follows them and only the way after the last one changes (`get_layover_splice`), so it books
  a free bay of another tile of the area when it sets off and, queued, takes one at the gate as without waypoints; the
  "next stop" checks look past the waypoints (`get_stop_after_route`). It queues only in front of the waiting area it
  queues for and only past its waypoints (`is_at_layover_group` in `layover_gate`). Before, it booked only the
  scheduled tile (both bays taken by line 3), queued with five ICOM tiles free, and stood at the gate of the first
  layover area on its way: on the bus station's stop tile 3224,3015, in front of the station's waiting bays, with line 1
  behind it. Scenario `layover_waypoints` (fails before: queued at 29,20 in front of another stop's layover tile).
- Parked (`is_parked_in_bay`, from arrival in `ziel_erreicht` until it moves): the bus is off the lane
  (`vehicle_base_t::is_off_lane`, skipped by `no_cars_blocking`, `is_free_for_passing` and the
  overtaking checks, so through traffic, city cars and other buses drive past) and drawn in its bay at
  the middle of the tile. It keeps the bay through ROUTING_1, NO_ROUTE, CAN_START and schedule edits;
  it pulls out when its lane on the tile is free (one side, or the far bay of both sides: the whole
  tile, it crosses the other lane) and the next tile can be entered (`may_leave_bay`, `leave_bay` in the `can_enter_tile` wrapper).
  Depot and deletion release the bay. Removing or rebuilding (also flipping) the stop building is
  refused while a bus is parked in it ("A bus is parked in a layover bay here."); buses on their way
  choose again when they arrive. A line edit that moves the entry off the layover within the same stop
  (stock keeps the route for the same stop) releases the bay and routes the bus anew. Queue order
  compares the time waited, so the tick counter may wrap.
- Bays are booked when a bus sets off (`plan_layover`), so a bus from nearer can get to the gate first, find every
  bay booked and queue on the way in, in front of the buses that booked them. When every bay of the area is booked, a bus at the gate
  takes the bay of a bus whose way to it runs over a tile it stands on (`take_bay_from_behind`, whatever its place in
  the queue: such a bay is of no use to the buses in front of it either); that bus queues instead and does the same
  at the gate if needed. Found at Praha-Uhříněves (2026-11-02, line 126): four buses out of
  the Vršovice depot booked all four bays (2703,2170 and 2704,2170), one out of Hostivař stood on 2702,2170, the start
  stop and only tile in, with them behind it, and the buses of five other lines queued behind those. Also: a bus queued
  for one tile never took a free bay of the layover tile right in front of the gate (`find_other_layover` found no
  route to the tile it searched from). Scenarios `layover_gate`, `layover_gate_near`.
- Departure order at a timetabled layover: a bus standing in the lane of a layover tile goes before the
  buses parked in its bays, also ones that arrived earlier or booked their slot (`is_way_out_over` counts
  the lane of a parked bus's own tile, `leaves_before` checks it for every parked bus). Before, the earlier
  arrival went first and could not pull out past the bus in the lane, which waited for it: Praha, Suchdol
  (King's Arms layover, line 107, 2026-10-28) had two SOR buses in the lane and bays, three in a circle
  and six queued behind for hours.
- Buses longer than a tile (2026-11-07, line 59 in Praha: Škoda/Solaris 24 m, 8+5+6 car units): such a bus takes the
  same bay on the tile it stops on and the tiles behind it that it drove over (`get_bay_run`: one-side or both-sides
  layover tiles of the owner's stops with the same layout, in a straight row; dead ends never), as many as hold it
  whole (`get_bay_tiles_needed`: its length in tiles, and heading north or west, where the front stops halfway
  through its tile, the tile of its last vehicle; 2 for the 24 m bus, at most `MAX_BAY_TILES` 4). The tiles are in
  `layover_tiles` (not saved: `restore_layover_bays` finds them again from `layover_pos`, the direction and the
  length), each holds the bus as the owner of that bay, so the queue, removal refusals, `take_bay_from_behind`,
  `may_leave_bay` (the lanes of all of them) and the departure order (`is_way_out_over`) see every tile. It pulls
  up to the end of the row: no place whose next tile of the row has that bay free (`find_place`); schedule the Hold
  on the row's last tile, else it moves on to it (`find_other_layover`). It is drawn centred on the bay's tiles.
  An area without a row long enough that it can drive into along the row and go on from to its next stop (dead
  ends, single tiles: `has_bay_run_for_us`, owners ignored; with waypoints, reached from the last of them, before
  2026-12-03 only the scheduled tile as a row's end) leaves it in the lane as before, never queued for good.
- Short buses keep the rows free (`get_long_places_lost`: pairs of free bays of a row before and after taking a
  bay): they take the bay that costs the fewest long places, so single tiles, dead ends and a row's end tile first,
  and another tile of the area instead of their scheduled one when that costs fewer (at most 16 tiles further,
  `find_other_layover`'s `max_loss`/`max_count`); with nothing else free they break a pair. This applies to every
  layover area, also where no long bus comes (it then only changes which bay of a row a short bus takes).
- Export: `layover` {pos, bay, parked, tiles} per convoy, `waiting_for.reason` `layover_bay`.
Long buses: scenarios `layover_long_pair` (24 m buses in a pair, short ones on the single tile beside it),
`layover_long_west` (heading west, the rear on the second tile; save/load and rotation while parked),
`layover_long_row` (row of three: long buses at its end, a short bus on an end tile) fail on the build before and
pass; `layover_long_deadend` (a long bus at dead ends stays in the lane) passes on both; the older layover scenarios
pass, `layover_cluster`/`layover_side` byte-identical, `layover_gate*` with the same results but other bays of the
pair. Seen in the GDI window: both directions drawn in the pair, off the lane, at the same place.
Tested headless (pak128.cs + the art as add-on): a 10-bay cluster (two junctions, five dead-end tiles,
two stops) with five timetabled lines; 18 buses for 10 bays (queue, every bay used, save/load);
one-side and both-sides tiles with through buses both ways; an articulated bus; curbside Hold;
rotation, deletion, depot, schedule edits, saves for 0.122.11 and 0.122.0; the 39 rail and road
regression scenarios byte-identical.
