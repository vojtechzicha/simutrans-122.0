# Stand bays (fork feature, no save change)

Bus stands off the lane (owner's go-ahead 2026-11-29, the Pelhřimov bus station: 17+ stands, a pulse where every stand
has a departure within 12 minutes; a row of stock stops jams, since a standing bus can be passed only with the other
lane beside it and the next tile free). A stand-bay tile is a layover tile (building flags `layover`, bits 16|32) with
`standbay` in bits 64|128 (makeobj key, `building_desc_t::get_standbay`; a stock exe and older builds ignore the bits
and see a plain layover tile, so its pak must not reach a PC before the exe): `standbay=1` on `layover=2` makes both
bays stands (2 layouts), on `layover=1` its outer bay; `standbay=2` on `layover=2` is a mixed tile with 4 layouts by the
stand's side (0 east, 1 north, 2 west, 3 south, the one-side order, placed and flipped as a one-side layover in
`tool_station_aux`): the stand on that kerb, a waiting bay on the other. Stand bays sit at 0.36 from the road centre
line (`get_bay_offset`, the pak's island kerb), waiting bays at 0.40 as before.
- Roles (`convoi_t::get_bay_role`: `BAY_WAIT`, `BAY_STAND`, `BAY_NONE`): the entry type picks the bay
  (`get_needed_bay_role`). A Hold uses the waiting bays through the layover rules as before; any other entry at a tile
  with a stand bay takes the stand bay on its driving side (`get_stand_bay`, `find_place` with `BAY_STAND`), only when
  it arrives (`layover_arrived`; `plan_layover` books nothing for it, so a bus far away holds no stand), never the far
  bay or another tile. Taken, or coming in on the side without a stand bay: it loads in the lane as at any stop, and
  the bay bus leaves after it (`leaves_before`). A bus in a stand bay pulls out in front of a bus standing still in a
  lane of its tile, also when it turns to leave across that lane (`may_leave_bay`, stand bays only; the owner: "if a
  bus is in a stand, it waits and the others go around it"); moving traffic still keeps it in (scenario
  `standbays_pullout`; Pelhřimov K: 325 no longer waits 7 minutes beside a town bus loading in the lane). Only tiles with a waiting bay form waiting areas and rows
  (`get_waiting_kind` in `is_in_layover_area`, `get_layover_group`, `find_other_layover`, `continues_bay_row`,
  `layover_gate`). A Hold whose next stop is a stand of the same tile waits on another tile (`next_stand_is_at`: it could
  not get across). A bus leaving a stand bay for a layover (a set-down stand, then a waiting bay; `plan_layover` books
  nothing while a bus stands in a bay) chooses its waiting bay as it pulls out (`leave_bay`, `find_bay_on_way`) as
  `plan_layover` does from an ordinary stop: a free bay of its scheduled tile, else of another tile of the area or of
  the same stops in reach (the way changes after the tile it pulls onto, or after its last waypoint); it queues only
  when none is free. Before 2026-11-29 it held in the lane of its scheduled tile and the bus in that tile's waiting bay
  could not pull out past it (19 minutes at the Pelhřimov pulse; scenario `standbays_setdown`); from then until
  2026-12-08 it only queued for its scheduled tile and never looked at the others (Tábor, aut.nádraží: line 453 set
  down at a stand and queued half an hour in front of the dead-end tile 2785,3015, held by line 408, beside 16 free
  bays; scenario `layover_stand_other_tile`). Choose signs never use them (`is_reservable` refuses layover tiles),
  drawing, parking, pulling out and saving are the layover's (`layover_phase`, `layover_pos`, `layover_bay`, saved
  since 122.12).
- Every waiting bay taken (the owner, 2026-12-08: "if all are full it stands at the last stop", bus stations only): a
  bus in a stand bay whose route ends at a layover stays in its stand until it can take a waiting bay there
  (`may_leave_stand`, from `road_vehicle_t::can_enter_tile` before it pulls out) instead of queueing in the lane in
  front of the layover; buses already queued there go first (`is_first_in_layover_queue`). It searches again only
  after a bay or the queue changed (`layover_changes`), and at least once a calendar minute. Convoy window "Waiting in
  the stand for a free layover bay at X", the same half-hour warning, export `waiting_for.reason` `layover_bay`. A bus
  at an ordinary stop leaves and queues as before; a bus longer than a tile with no row of bays for it leaves and
  stands in the lane there as before. It holds its stand meanwhile, so the next bus for that stand loads in the lane.
  Not saved: after loading it searches again. Scenario `layover_stand_wait`.
- Platforms: stand-bay tiles are stands (`is_no_stand`), a stand is the tile and travel direction as before. Schedule
  editor and line window: ", stand 7" (", stand bay" without a number) for a stop there, ", waiting bay" for a Hold,
  and "(no stand bay this way: loads in the lane)" when the line comes in on the other side
  (`platforms_t::append_entry_platform`). Picking stops, the tooltip names the tile's bays
  (`platforms_t::describe_bays`, also in the building's info window: "Stand bay 7 (west kerb, southbound) · waiting bay
  (east kerb)"). Convoy window and the label over the bus: "Waiting at X until 14:33", "Loading at stand 7. Departure:
  ...", "Loading in the lane, stand 7 taken", "Loading in the lane: no stand bay this way" (`append_departure_text`).
- Test objects: `tools/fork-standbays` (placeholder art, README), built into `tests/addons/fork-standbays-placeholder.pak`,
  which `tests/run.sh` loads for scenarios with a line `# addons: NAME`. Scenario `standbays_pulse` (2 × 7 tiles, 21
  stands, 17 lines in a pulse, 4 lines that wait in waiting bays, through buses, save/load and rotation while parked):
  every bus in its own stand bay, Hold buses in waiting bays, nobody in the lane, every departure within a minute; the
  build before parks buses on other tiles and the far side, cannot place the mixed tiles and has no stands. The
  layover and platforms scenarios are byte-identical.
- Layout lessons from the Pelhřimov check (2026-11-29, harness with the real lines and IDOS minutes, 2 x 7 tiles, a
  U): a lane of mixed tiles must be one-way on every tile (a road vehicle starting a new leg turns on the spot, so a
  bus in a waiting bay south of its stand drove north to it and found no stand bay that way; signs at the ends only
  are not enough); a Hold must end early enough for the drive round the U (5-9 minutes at the pulse: 3 minutes
  before departure gave 25 of 49 departures within a minute, 10 minutes 43-44); a single set-down stand at the U's
  entry queues buses into the U (better on the approach road); two lines on one stand two minutes apart do not fit.
