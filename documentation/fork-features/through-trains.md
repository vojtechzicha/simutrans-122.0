# Through trains, passed stops and extra services (fork feature, save 122.24)

Asked by the owner on 2026-12-11/12: a few trains run Brno - Praha - Děčín beside the busy Praha - Brno and
Praha - Děčín lines, and coaches run beside the local buses. The route planner ignores how often a line runs, so one
direct edge always beats a change and everybody waited for the rare train or coach. Design and prototype numbers:
`documentation/fork-through-trains-plan.md`.

## Behaviour

- **Change point** (schedule entry flag `schedule_entry_t::change_point`, the schedule window's Through tab, "[change
  point]" behind the stop in the list). The planner (`haltestelle_t::rebuild_connections`) gives the train edges up to
  that stop and from it on, none across it, as if the train ended there and began again; the stop counts as a
  transfer stop for that schedule. Passengers keep planning on the lines they change to.
- **Passengers decide when they board** (`haltestelle_t::fetch_goods` with the convoy's `ride_rules_t`). A waiting
  passenger whose planned next stop V is a stop of the train boards as ever, unless their next leg after V (the route
  the halt at V would give them, `find_ride_through`, one search per leg) ends at a later stop of the train beyond a
  change point: then they board for that stop and stay aboard (`ware_t::planned_via` = V). A second pass takes those
  whose V is not a stop of the train at all (the passed stop, Praha-Libeň, ...) when their next leg after V ends beyond
  the cut. Chained cuts are followed leg by leg (up to 8). The train's freight list shows them going to their real
  next stop.
- **The first to leave still wins** (`convoi_t::take_boarded_passengers`, `vehicle_t::take_boarded`). A rider who
  boarded here with a planned change V is taken over by another train of the owner that starts from the stop first
  and goes to V, and becomes an ordinary passenger for V again. If the through train only passes V, the estimate
  counts it as reaching V after the stops before the cut (`ride_cut_t::from`).
- **Passed stop** (`schedule_entry_t::passes`, kept with the entry before it). The train never drives there, stops,
  loads or unloads there; the planner cuts at it like a change point and gives no edges to or from it for this
  schedule. In the window: select the stop and press "Pass this stop" (the entry is removed and becomes the passed stop
  of the one before; at least three entries); it shows as an indented row "passes X (planned as a change)" under that
  entry; "Stop there" makes it an entry again, after the current one. Boards of the passed stop do not list the train.
  Kept outside the entry list on purpose: some 280 places walk schedules for the next stop (driving, coupling,
  platforms, boards, slots), and none of them has to know about it. The entry before may be a waypoint (a train
  routed round the stop by waypoints): both the planner and the boarding honour the passed stop there. "Return
  ticket" moves each copied entry's passed stop to the right side (the copy of entry i+1 takes the stop passed
  between i and i+1; the last entry, which now turns back, takes the one before it).
- **Extra service** (schedule flag `schedule_t::extra`, the Through tab's "Extra service", any way type). Where an
  ordinary service also calls, the planner does not use the schedule. Waiting passengers choose it when it stops.
- **Stops of only extra services** (the owner, 17 Dec 2026). A stop where only extra services carry a goods category
  is planned as if they were ordinary there. This holds when no ordinary line or lineless convoy carries it there and
  no walking link leads to a stop with one. Walking links count by hand (0 group or costed 1-8) and automatic ones
  (passengers). A link to another stop of only extra services does not count, and "No walk" does not either. A line
  without vehicles carries no category, so it is no service. Such stops: `haltestelle_t::is_extra_only(catg)`, bits
  in `extra_only`. `rebuild_extra_only` computes them for every stop at the start of each reconnection sweep (with
  the 0-groups, before any connections), so every stop sees the same flags. In the owner's game it takes 4 to 13 ms
  for 13,940 stops. The automatic links use the same candidate rule as the walks themselves
  (`get_automatic_walk_candidates`). In `rebuild_connections` an extra schedule has a mode per category:
  - planned in full at such a stop (edges, consecutive stops, far-reach classes);
  - at its other stops, only the edges to such stops, and the stop counts as a transfer stop (those who rode from
    such a stop change there);
  - otherwise not at all.
  So trips to and from such a stop are planned on the service and queue for it as for any line. The stop is no way
  through: one service there makes it a non-transfer stop as in stock, so the planner never routes a trip between two
  other stops by changing there.
  An ordinary line at the stop, or a link to a stop with one, takes the service out of the plan at the next
  reconnection (every such change bumps the schedule counter). Passengers then re-plan, and the service is extra there
  again.
- **Boarding** (`fetch_goods`). At a stop of only extra services the service loads like an ordinary one, returning
  passengers included. Elsewhere it first loads those planned to such a stop (next stop one of them), then the
  others choose (`fetch_extra`). When the vehicle loads, each waiting passenger (by destination) compares the
  planner's weight of their plan from here with riding the service to each of its later stops T: `WEIGHT_WAIT` +
  (k+1)·`WEIGHT_HALT` + the planner's weight from T (as if the planner knew the service). The lowest T wins and they
  board for it if that is no more than their plan; a tie goes to the service, which is here. Counting the wait keeps
  passengers off detours: without it a circular coach took people the long way round (prototype: 2,445 wrong-way
  rides in a day, 0 with it). Riders keep their planned change (`planned_via`) unless T is it, so a regular bus
  leaving first for that change takes them back, without comparing arrivals (the coach never goes there): a coach
  that stands long at a stop keeps only those who board after the last regular departure before it. At T they
  alight and plan on as usual. A T whose Reach covers the destination counts 0 from there, so riders may also get off
  at a stop only the service calls at. Passengers waiting at a stop 0-linked to the one where the service stands do
  not board it (each stop keeps its own waiting list). Change points and passed stops play no part on an extra
  service. The weighing counts stops, as the planner does, not distance: a coach that calls at more stops than the
  regular line on the way to the same place gets nobody for that pair.
- Before 17 Dec 2026 the planner skipped extra schedules everywhere. A stop of only extra services then had no
  connections and counted for no far reach. Trips from its houses were booked as "no route" at that stop, or found
  their nearest regular stop by far reach. Trips to it were never made. The service set passengers down there but
  never picked anyone up, even with walking links.
- Choices are remembered per (planned change, destination) and per destination for the stop the vehicle stands at
  (`ride_rules_t`, owned by the convoy, `convoi_t::prepare_ride_rules` / `get_ride_rules_at`) until it stands at
  another stop or the routes change (`karte_t::get_schedule_counter`); the searches go one origin at a time so
  `search_route_resumable` resumes. Ordinary trains pass no rules and load exactly as before. The held-at-platform
  boarding (`load_while_held`) uses the rules made at that stop.

## Save and other formats

- 122.24: per entry `change_point` (byte) and `passes` (koord3d) after the board texts; the schedule flags byte
  (122.8) gets bit 2 for extra; `ware_t` writes `planned_via` (halt id, 0 none) after `zielpos`. The packet stays 16
  bytes (`planned_via` sits in its padding).
- Saved for an older version (`-saveversion`): a change point on a regular stop is written as a Terminal (everybody off
  there, the nearest old behaviour that does not draw everybody past the change); passed stops, extra and
  `planned_via` are dropped (the line is then planned as an ordinary one).
- `sprintf_schedule`/`sscanf_schedule` (tools, network): the extra bit in the header flags; per entry four more values
  after the board texts (change point, passes x, y, z).
- `same_except_board` leaves the two entry fields out (they change no driving: running times and delays are kept);
  `operator==` compares them (`same_through`).
- Export (`-export`, viewer): schedule `extra`, entry `change_point`, `passes`, `passes_halt_id`.

## Tests

Scenarios (`tests/run.sh`): `through_change_point` (planned via Praha, 40 ride through, 30 for Praha; save/load keeps
riders, flag and planning; Praha passengers off, through riders on to Děčín), `through_handover` (the south train
leaving first takes all 70), `through_passes` (passed Praha: riders through, Praha passengers stay for the south
train, off at Děčín), `extra_coach` (road ring, South also has a local line: the coach is never planned; West -> East board for East with
their change kept, nobody for North; at East those for North stay, those for West board; save/load), `extra_coach_handover`
(the local bus leaving first takes the coach's riders), `extra_only_stop` (South only the coach: West -> South and South -> East
planned on it and queued for it, West -> East still via North; save/load; a walking link by hand or automatic, or an
ordinary line at South, takes it out of the plan again), `through_gui` (the Through tab: pass a stop, extra on, close,
reopen, stop there, extra off, through the text form, the planner's route gone and back), `through_passes_waypoint`
(the passed stop after a waypoint entry). Harness commands: `paxr`, `changepoint`, `passes`, `extra`,
`expect_route`, `expect_via`, `expect_aboard`, `expect_through`, `expect_waiting`, `expect_entry`, and on a loaded
game `setextra`, `setchangepoint`, `findlines`, `ridescan`, `linerides`. 52 of 52 scenarios pass.

On a copy of the owner's game (FORK-CZR-VZ.sve of 11 Dec, 122.23): loads; the three Flixbus lines (923 x2, 100) set
extra and 6 game hours run: the coaches carry passengers, some riding past their planned change (up to 78 per coach);
saved at 122.24 and loaded again with riders and flags; saved back as 0.122.23 and loaded. Run time 331 s against
326 s for the same 6 hours without (the extra rule plus one full reroute). In the prototype on the same save, a scan of
a coach stop's waiting passengers cost 0.1 to 1.7 ms. Change point at Praha hl.n. on S9 (Os221/2 Milovice - Strančice,
7 trains, through Praha) and on R9 and R19 (Praha-Vršovice - Brno via Praha hl.n.), 4 game hours: the S9 trains carry
33 to 49 passengers each past their planned change; at a stop up to 6 of the waiting would ride through, on R9/R19
almost nobody (their next leg after Praha goes elsewhere); one scan of a stop's waiting passengers with fresh choices
0 to 3.3 ms (Kutná Hora, Brno hl.n.), 4 to 11 ms for all stops of a line.

Not built: a "(through)" marker in the freight list (through riders show their real next stop) and a "passing" row
on the passed stop's window. Not tested: coupled trains with a through or extra part (the code passes each part's own
rules), the schedule window on the Mac screen (tested on the headless display; clicking a row of the entry list does
not work in the headless harness, also for rows without the feature), Ex3/4 and Ex3/5 themselves (no trains).
