# Coupling trains (fork feature, savegame 122.6)

Two lines share a trunk with one train, like R12 Brno -> Zabreh -> Sumperk / Jesenik: R12a and R12b
keep their full schedules, and a schedule entry of R12b says "Couple with R12a, wait up to N min"
(`schedule_entry_t::couple_line_id` / `couple_max_wait`, rail schedules only; schedule dialog row
"Couple with", entry list shows `[+ R12a]`). R12a is the primary, R12b the joining train; the
primary line carries no setting, it learns from the stop's `registered_lines`. All logic is in
`simconvoi.cc` (block "Fork: coupling of trains") plus hooks in `vehicle/simvehicle.cc`.
- When: both trains stand at the stop of that entry and both schedules go on to the same next stop
  (`can_couple_here`, waypoints skipped). One partner per train. Whichever train is ready first waits
  up to the max wait (`expects_partner`, counted from when it would otherwise leave; the timetable
  slot is held in `couple_hold_slot`, so it leaves late but in its slot). Needs the calendar.
- Getting next to each other: `cut_route_before_partner`, called from `block_reserver`, cuts a
  train's route right before the tiles of its partner standing at its next stop, so a signal that is
  red only because of the partner turns green and the train stops behind it (or head to head). At a
  choose signal `reserve_to_partner` routes to the partner's platform (`couple_search` mode of
  `check_next_tile`/`is_target`); a partner still running in (route reserved into the stop) makes
  the train wait at red and try again; no way there falls back to the stock choice.
  Single-track stations (`P`/`LT`): at the `P` (only when the partner already stands at the stop
  the train goes to now, i.e. no schedule stop in between) and again at the `LT` (the partner may
  have come after the claim) `find_partner_track` claims the platform right behind the standing
  partner (`couple_in_station`: the search does not pass a signal or boundary that applies; no
  platform tile left behind it, or its track taken: the stock choice). At the `LT` a train also waits
  while its partner is DRIVING into the stop (at most 30 calendar minutes, `section_waited_long`).
- Different platforms of the same stop (no choose signal, or no way over): they couple anyway. The
  joining train's vehicles move to the track behind the primary, the way the primary came in
  (`couple`, needs those tiles free of other trains and long enough). When that way is taken, too short
  or not known (after `pass_standing_partner` the primary's route ends behind it: R10 at Hradec Králové
  with the electric in front, where the returning diesel comes in before the outgoing one has left),
  `find_couple_place` looks for a row of free tiles of the stop for both: where the primary stands,
  ahead of it too; on the joining train's platform; on the nearest other free track. Electrified if
  either needs it; on the last two the primary jumps as well, so there must be a way on from there
  (`can_leave_from`). Only with no such track do they keep waiting. Not realistic, but it keeps a missed
  platform from breaking the pair (the owner, 2026-12-16: jumping between platforms is fine).
- Every wait is bounded (max wait at the stop; red at a choose signal only while the partner's route
  already leads into the stop), so a pair that cannot get together runs separately. Two warnings in
  the message window: both stood at the stop but could not couple (no free track behind the
  primary), and a train from an older save that cannot reappear after uncoupling for 30 calendar
  minutes (1/8 month without the calendar) because its platform stays occupied (`uncouple_since`, not saved).
- Joining (`couple`, from `laden()` when both stand at the stop): the two rows of tiles
  become one, the primary's vehicles first, then the joining train's, laid out anew along it in the
  primary's direction (`lay_out_on_route( true )`: the front stays where the front train stood, halfway through its tile heading north or west as `hop()` stops it, the rest packed behind; the stock reversal code packs from the rear instead), the tiles it stands on reserved for the
  primary. The row goes on over free tiles of the stop at both ends (`free_platform_beyond`), and
  the train is put where it covers the most tiles of the stop, nearest to where the front stood: a
  train stopping right behind its partner (whole tiles, halfway heading north or west) can stand
  partly beyond the platform, e.g. R18/1 on the switch 5297,3537 at Staré Město with a free platform
  tile at the other end, and the coupled train then held that switch until it left. Revenue for the trip in is booked before the move, and moving vehicles count as no
  trip (`last_stop_pos` is reset). The joining train goes to state COUPLED: out of the sync list, its `fahr` still points to
  its vehicles (for its window, finances, save) but the vehicles belong to the primary
  (`coupled_first`, `get_vehicle_owner`, `get_own_vehicle_count`). Fixed costs, goods categories,
  revenue, running costs (and their share of way tolls), distance, average speed and transported
  goods stay with each train and line; at every stop each part loads for its own schedule (portions
  in `hat_gehalten`), and the joined train's minimum load and maximum wait (counted from its own
  arrival) hold the whole train too.
  At most 255 vehicles together (the vehicle count is a uint8). A primary's load
  (`calc_loading`), sale value (`calc_restwert`) and purchase cost count only its own vehicles. The joined train's schedule follows
  (`follow_to_stop` on arrival, `advance` on departure and at each of its waypoints the pair
  passes (`vehicle_t::hop`), its open timetable slot is marked used too, unless a train of that line that came first can take it;
  the joined line's timetable never holds the coupled train). After a schedule change of either
  train while coupled (a line edit, or the primary's own schedule sending it elsewhere),
  `resync_coupled_schedule` points the joined train at its entry of the stop the primary is at or
  goes to that leads on to the same next stop, so only edits that really make the schedules differ
  part the pair.
- Line edits (any train): `check_pending_updates` keeps a train's target while that stop is still
  in the schedule in the same place (the stop before or after it unchanged, waypoints ignored),
  else goes to the first following stop still there (`find_matching_entry`). The stock scoring
  compared entries at fixed distances, so e.g. a waypoint inserted at the start while a train went
  to one of the last stops made it skip that stop.
- Parting (`part_here`, from the primary's first `laden()` after arrival, since arrival runs in
  `sync_step` where nothing may join the sync list): at a stop the joined train's schedule skips, or
  where the next stops differ (again at departure, for a schedule edited while standing). Both become
  trains of their own standing where they are (`release_coupled_in_place`: each holds the tiles its
  vehicles stand on), each loads and leaves by its own timetable, waits and coupling rules. The part
  that must leave through the other one (the rear going on, or the front turning back) changes places
  with it when it leaves (`pass_standing_partner`, in `drive_to` before `vorfahren`): when the first
  tiles of its way out after its own are all the tiles of a LOADING train of the same owner at the
  same stop whose line couples with ours (either way), the two rows become one, we are laid out at
  the end we leave from and it behind us facing the same way, and our route is the rest of the way
  from there. Stateless, so it works after loading a save too. Instant, like the coupling move.
  Found on R18 at Staré Město (2026-10-10): R18/2 (primary, in front) turns back there after a long
  wait for the returning R18/1, R18/1 (behind) goes on to Luhačovice. Before, the joined train went
  off the map until the primary left (`uncouple_here`, UNCOUPLING), so R18/1 waited invisibly for
  R18/2's departure an hour later, and R18/2 waited for an R18/1 that could not come back.
  UNCOUPLING remains only for saves of older fork builds: such a train takes over `uncouple_span`
  as the primary leaves it (`handover_tile`, `step_uncoupling`) and appears at its rear.
- Missed coupling: a primary that leaves alone after the max wait gives its slot to the joining line
  (`simline_t::add_missed_coupling`); the next train of that line arriving alone at that entry takes
  it (`late_slot`, `running_late`), does not wait for the gone partner, and leaves at once. While
  late it takes the oldest unused due slot at timetabled stops (`get_late_departure_slot`) until a
  slot lies ahead again or it couples; spare time at the branch terminus recovers it.
  The missed slot is for the late train of that slot only: a train that comes nearer to the next slot
  drops it (`take_missed_coupling`), and so does one whose next primary stands at the stop or runs in
  (`hat_gehalten`). Before (2026-12-16), a primary that left alone because no train was due made the next
  one leave at once beside its own primary, which then missed it too, and so on every round (108 minutes
  late at Hradec in a test; two R18/1 ran alone and late like that in the owner's game).
  A primary does not wait at all, and hands over nothing, when the joining line already left in the
  slot it would take from its coupling entry there (`is_departure_slot_used`): the joining train
  waited for it and is gone. That is the S4 case (planned 2026-10-14): "S4 Ústí 2nd unit" runs
  Bubny - Kralupy only, is left at Kralupy by one S4 Ústí and taken back to Praha by the next one
  from Ústí; a late S4 Ústí used to wait another 10 minutes for the unit that had left, and its
  stale missed slot later sent a unit off from Kralupy without waiting for its train. Tested on a
  rebuild with the real minutes (3 primaries, 2 units, 960 minutes per month for real running
  times): pairs part and recouple every hour, a primary held 23 minutes at the far end leaves
  Kralupy on arrival (still late). On that layout the inbound primary does not fit in front of the unit (the pair
  stopped with its front at the platform end) and they couple across platforms, i.e. the unit
  is moved behind it; expect the same at Kralupy unless the platform has room.
- Other: depot entry of a coupled primary takes both trains in as two convoys; deleting either
  train keeps the other (a deleted primary leaves the joined train standing where it is); the joined
  train's schedule window is refused while coupled; the convoy window shows
  "Uncoupled, waiting for the platform", waiting for the partner, "Running late"; the departure
  board lists the joined train's destination with the primary's time; JSON export `coupling`,
  `coupled_with`, `running_late` per convoy (each lists only its own vehicles) and `couple_line_id`,
  `couple_max_wait` per schedule entry.
- Removing both trains of a pair in one step (28 Dec 2026): `self_destruct` parts a joined train from the leading one
  at once. In the state SELF_DESTRUCT `is_coupled_primary` took it for a leading train; with a `coupled_first` left from
  an earlier pair it kept vehicles the other one had deleted (crash). Scenario `coupling_remove_both`.
- Convoy window of either train while coupled: a panel under the destination names the other
  train (in front/behind, button opens its window, names cut to 48 characters), its line, where
  the two part (`convoi_t::get_uncouple_halt`, the laden()/follow_to_stop() rules played forward
  over both schedules; "Stays coupled" if they never part) and its load. The Freight tab lists
  this train's freight, then the other's (`build_freight_info`, uncached, since the other train's
  own window uses its cache; `get_freight_info` counts own vehicles only). Vehicle Details lists
  the whole train front first with a heading per part ("This train:", "Coupled train:").
- Saved (122.6): the entry fields, both handles, `coupled_first`, `handover_to`, the span, the wait
  and late state, the line's missed slots. The primary saves its own vehicles and the joined train
  its own; `finish_rd` of the primary joins them again. `-saveversion 0.122.0` writes a joined
  train as a train of its own (state ROUTING_1) behind the primary; one waiting to reappear keeps
  its old tile positions (rare, short window).
Tested headless on pak64 with a throwaway harness (not committed): couple, run, split, rejoin,
terminus reversal while coupled, the primary turning back through the span, choose signals with the
partner on the other platform, coupling across platforms without choose signals, missed coupling with timetable and late running, save/load while
coupled, uncoupling and waiting, downgrade, deleting either train, depot entry. The GUI parts
(schedule dialog row, convoy window, departure board) are compiled but not seen on screen.
Scenarios: `coupling_r18`, `coupling_s4`, `coupling_meet` (the Hradec case), `coupling_missed_loop`.
Parting in place tested headless (pak128.cs) on a small rebuild of the R18 layout: two pairs on a
60-minute timetable, the primary turning back at the parting stop after waiting for the returning
branch train, the rear part changing places to leave on time; the reverse order (primary goes on);
save/load while parted; the 33 rail regression scenarios unchanged except the parting events.
