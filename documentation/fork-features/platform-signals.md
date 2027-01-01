# Platform signals and station boundaries (fork feature, savegame 122.7)

Design, station layouts and test results: `documentation/fork-rail-signalling-plan.md`. Two new pak
objects (roadsign flags `PLATFORM_SIGNAL`, `STATION_BOUNDARY`; makeobj keys `is_platformsignal=1`
with `is_signal=1`, and `station_boundary=1`; art and pak64 placeholders in `tools/fork-signals`,
`steam-fork.sh signals FILE.dat` builds pak128 ones into the pakset folder). The owner's pak128.cs
objects come from the pakset repo (`VZ-Signals-rail.pak`, built with the fork's makeobj): `P` as
`VZ-Signals-D3-P` and `VZ-Signals-D1-{New,Old,Dwarf}-P`, `LT` as `VZ-Signals-D3-LT` and
`VZ-Signals-D1-{New,Old,Dwarf}-LT`; a `P` has 8 images (16 with a wired set), an `LT` exactly 4
(more would make it a traffic light). An `LT` applies to the direction its image shows, like a signal:
`roadsign_t::applies_to` reads its stored direction as the one it applies to (a stock one-way sign's
is the blocked one), so an `LT` that looks right is right; its art keeps the signal image layout
(see `tools/fork-signals/README.md`):
- Platform signal `P`: one-way exit signal at each end of a station track. It applies only to trains
  leaving in its direction (`roadsign_t::applies_to`) and sets no ribi mask, so the track stays
  two-way. Rail code asks `rail_vehicle_t::is_stop_point` (a signal that applies, or a station
  boundary entered) wherever stock code asked `has_signal()`: `block_reserver`, `can_enter_tile`,
  the PR #1 detour signal count. A `P` acts as a normal signal unless the train leaves the station
  through an `LT` before any other signal: then `is_platform_signal_clear` follows the route and the
  next schedule legs (halts without signals included) to the `LT` of the next station, checks all
  those tiles free (no end within a schedule cycle: stays red), picks a track there with `find_station_track` (stopping: a stop position of the
  right platform type that leads on to the next stop; passing: a free track up to a `P` from which
  the route goes on; planned track first; searches never pass a signal that applies) and claims it.
  A track without a platform (a passing loop, a through track) is claimed from its last switch on
  (`get_claim_start`); before, nothing was claimed there, so trains from both ends could head for the
  same last free loop track and one stood at the `LT` for good ("No free track at ?", e.g. the
  Nepřevázka loop with 7 trains). Every track choice (planned first, stopping and passing, at the
  `P` and at the `LT`) also refuses a track whose way out of the station runs over a tile held by a
  train whose own way out runs over that track (`locks_with_others`, `track_locks`, `get_way_out`:
  that train's route on from the tile, or from its claim when it claimed the station a leg ahead,
  then on from its stop to the next one). Čachovice: two northbound trains on the tracks whose exits
  run over the southbound platform, with a southbound train standing on it, no longer happens.
- Station boundary `LT`: sign outside the outermost switch where a single-track line enters a
  station, facing entering trains. A train reserves only up to it; at the `LT`
  (`is_station_boundary_clear`) it reserves the throat into its claimed track, or waits there
  briefly. Without a claim it chooses a track there.
- Two station boundaries in a row (no save change, 2026-10-30): a passing train whose track ends at the
  `LT` of the next station, where its route stops, chooses its track there only at that `LT`, while
  its planned way runs to the schedule's stop tile. Praha: the junction area between the `LT` out of
  Vršovice and the dwarf `LT` 2545,2121 into the ONJ siding yard (skupina A). The lock rule above
  followed that planned way, so a train standing on the stop tile's track, waiting to leave through
  the area, made every train for that tile refuse the area although 5 of the 6 tracks were free ("No
  free track at Praha ONJ - skupina A"). The trains filled Vršovice, and the one in the yard then
  found no Vršovice track to pass through (17 trains stuck, the jam reaching Praha hl.n.). Now such
  a train first makes the choice it would make at that `LT` (`next_station_takes`, from a `P` and
  from an `LT`): none free, it waits where it is with "No free track at <that station>"; else its
  way out ends at that `LT` (`way_out_free_beyond` in `locks_with_others`). Layouts without two
  boundaries in a row are unchanged. A passing train's "No free track at" now names the station it
  passes (`get_passed_halt`), not the one its route ends at (railjet 277 in the yard said Praha
  hl.n. while Vršovice was full). The same layout is at Přerov (5313,3005) and Chomutov (1411,1504).
  Tested headless on a rebuild (2-track terminus, `LT`, single track, `LT`, junction area, `LT`,
  3-track yard; one line with a 30 minute timetable at both ends): the old build locked with 3, 4
  and 5 trains within 40-60 minutes; the new one ran 3 and 4 trains at the timetable's rate (19 of
  20 stops in 5 hours); 5 trains for 5 tracks lock in both, with true wait texts now. On a copy of
  the owner's save (16:07, 2026-10-30) the old build went from 46 to 68 stuck trains in 2 hours,
  the new one from 25 to 4, the three railjets moving within 15 minutes.
- Entering a single-track section through another signal (no save change, 2026-10-30): a plain or autoblock
  signal, or a choose signal that chooses nothing (a station boundary on the way), behind which the route leaves
  through a station boundary that applies the other way before any signal that applies, acts as a `P`
  (`get_leave_boundary`, from `is_signal_clear` and `is_choose_signal_clear` into `is_platform_signal_clear`):
  the line up to the boundary into the next station must be free, and the train claims its track there before it
  goes. Before, it reserved up to that boundary and waited there for a track, on the line. Praha-Vršovice: five
  stubs between its east `LT`s and the `LT`s of the junction beyond, entered from Eden through the plain signals
  2548,2101 and 2548,2103 and from ONJ through the choose signal 2552,2105. Os 2538 and R 864 stood on two of
  them waiting for a Vršovice track, and every Vršovice track held a train waiting for those stubs: 30 trains
  stuck, also with the two-boundaries fix above. On a copy of the 18:26 save the old build went from 21 to 94 stuck
  in 4 hours, with this fix the jam cleared within an hour by itself (5 stuck at the end, Brno trams and coupled
  trains). Pre-signals already ask the boundary after them; priority and long block signals are unchanged. The
  harness command `ltentries` lists the signals this applies to (330 signal directions on the owner's map, an upper
  bound: it follows every branch). A `P` in place of such a signal does the same and works with older builds too.
  Impact elsewhere (`standwatch`, 4 hours on copies of the owner's game, with and without this fix): on the 10/28
  autosave without the jam trains stood 41 minutes in all at those 328 signals against 31, rail stops +0.09%, the
  same stuck counts; on the 18:26 save the differences were within what two runs of the same build differ by (0.2%
  rail stops, 90 train minutes at those signals). New waits there say "No free track at" (Vršovice, from Eden and
  ONJ) or "Keeping the last track at X free" (the choose signals into Hostivař 2635,2122 and Libeň 2611,2030).
  Tested headless on a rebuild (`tests/layouts/lt_entry.inc`, scenarios `lt_entry_*`): with a plain signal the old
  build locked with 3 and 4 trains, the new one runs both at the timetable's rate; with a `P` both builds run.
- Tram stops are no station tracks (no save change, 2026-10-30): `get_station_tracks` skips the stops of a halt
  for another waytype than the train's (`is_stop_for_other_waytype`, the vehicle's own waytype as `stop_wt`, so
  trams still count their stops). Vršovice's halt includes the Ukrajinská tram stop, two more tracks, always free
  or held by a tram, so the station never looked full: the last free track at a `P` (`keeps_last_track`), keeping a
  track for the other direction, `station_can_release` and the lock checks all misjudged it (the keep rule
  counted a tram track as usable when Os 9109 took the last Vršovice track while Os 2538 waited for one). On the
  copy of the 18:26 save this fix alone cleared the jam too (32 stuck after 20 minutes, 5 after 4 hours); 4 hours of
  the 10/28 autosave: rail stops +0.2%, standing time -1.2% against the old build. Scenario `station_tracks_tram`.
- Claim (`convoi_t::claim_path`, `claim_first`, `claim_stops`, saved 122.7, reserved again in
  `finish_rd`): the path from the `LT` through the chosen track; only its platform tiles are
  reserved. `drive_to` routes through it (`route_via_claim`) and releases it when `claim_stop` (the
  schedule stop entering that station) left the schedule, its way misses the `LT`, or there is no
  route; `leave_tile` keeps it on a track the train is leaving, depot/destroy release it, a `P` or
  `LT` of another station drops a stale one.
- Choose signals: the walk also ends at an `LT` and at a `P` that applies before the stop; then a
  passing train takes any free track up to its `P` (through-choose) instead of the PR #1 detour.
  A stopping train's choice (stock search and `find_station_track`) takes a platform other than
  the planned one only if its way on to the next stop is at most 1.5x + 8 tiles of the planned
  one's (`leads_on_like_planned`): `P` leaves tracks two-way, so without it a train could take the
  other side's platform of a station with a crossover in one throat only and have to go back.
  When the planned stop position has no way on at all (the next stop is not connected, e.g. track
  missing), no track counts as leading on and the choice is made as without a next stop: the train
  goes there and stops with the stock no route message. Before, it stayed red at the `P` or choose
  signal for good, and every try searched the whole network once per track (2026-10-15: Os 19614 at
  Roudnice for Bříza obec, about 0.4 s each second, the owner's game fell from 25 to 12 fps).
  A platform whose way on turns off at a switch and then runs over another platform of the same
  stop (`runs_over_other_platform`, `ONWARD_CROSSING`; a far-side track whose line on leaves only
  from the others, e.g. Olomouc hl.n. 5172 for trains turning back to Bystrovany) is taken only
  when no other is free: a second pass inside each bay phase of the bays-first order, so no new
  waits. Tram and road stops of a combined halt do not count as platforms there.
  Within each of those passes a stopping train takes the shortest free platform that fits it, not
  the nearest (`get_found_platform_length`: suitable halt tiles in a row back from the stop
  position; ties go to the first found), so long platforms stay free for long trains. "Fits" is
  `convoi_t::get_platform_length_needed`: its own length, plus its coupling partner's when it
  couples at that stop (the partner at the stop or on its way in, else the longest train of the
  lines it couples with there); if no platform holds both, the longest one. Each found platform
  goes to `track_search_taken` (no target any more, but the search still runs through it, unlike
  `track_search_excluded`) and the search runs again until none is left or one fits exactly; a
  platform no better than the best so far skips the way-on check. Only when the planned platform
  is not free or not suitable. Tested headless (base took the first 8-tile platform, new the 6-,
  3- or 2-tile one; a coupling pair of 2+2 tiles the 8-tile one, not the 3-tile one), the
  regression set unchanged.
  Both platform searches (stock choose, `find_station_track` for a stopping train) and the
  `can_enter_without_turning` probe first run with
  `stop_search_halt` set: `rail_vehicle_t::get_ribi` never lets them run on out of a platform's far
  end. `route_t::find_route` enters each tile only once, so a way through a goods platform, round the
  throat and back could reach a free platform from behind and close its stop tile before the way in
  from the front got there (Bylnice: a train red at a choose signal beside a free platform). If that
  finds nothing, the old search runs (a platform reached only through another one).
  Those searches judge a signal or boundary by the direction the train leaves its tile
  (`get_exit_dir`), as `is_stop_point` and `roadsign_t::applies_to` do; on a curve that is not the
  direction it came in (Holubice: a passing train took a `P` on a throat curve as its track's end,
  its way on ran into an occupied platform and it stood at the `LT` for good).
  `P` at both ends of every track is the normal exit signal of double-track stations too (plan 3.7.1).
  The PR #1 hold walk stops at an `LT` and after the first signal past the train's exit signal.
- Schedule waypoints: the route runs through the waypoints ahead up to the next stop (stock
  `drive_to`), and every track choice at a `P` or `LT` keeps them (`find_station_track`). A
  stopping train keeps the way up to the last waypoint (`get_last_waypoint_index`) and searches a
  free platform only from there. A passing train with a waypoint on its planned track takes only
  that track; from another track the way on goes through the waypoints beyond it
  (`convoi_t::calc_route_on`, also in `route_via_claim` and `route_through`). Platform type, next
  stop and `claim_stop` come from the stop the route ends at (`get_route_entry`), not from the
  waypoint entry. Before, a busy planned track sent the train the shortest way on and it skipped
  them (R8/R12 passing Blazovice skipped the three waypoints to Brno hl.n.).
- A save for an older version (0.122.6 for the previous fork build, 0.122.0 for the stock game)
  writes `P` two-way (older builds treat it as a plain signal, and a one-way one would make the
  track one-way) and leaves out claims. Such a file is for the older exe only: loaded back into
  this build the `P` stay two-way and trains stick at them, so keep the 0.122.7 save. Convoy window: "Waiting for the single track", "No free track at X", "Waiting to
  enter the station". Export: optional `claim_boundary` on convoys.
- Last free track (no save change, plan 3.8): at a `P`, a train about to claim the last free track
  of the next station X (`keeps_last_track`) first checks that some train at X could still leave
  it afterwards, the newcomer included: it leaves without a single-track section, already holds
  its claim elsewhere, or its next station (`get_section_after`, found through the station
  boundaries) has a free track or is the one the newcomer leaves; one station further (two-step
  look, `station_can_release` depth 1) the same for the trains there. Otherwise the `P` stays red
  ("Keeping the last track at X free", `SECTION_WAIT_LAST_TRACK`). A station's tracks
  (`get_station_tracks`) are its platform rows plus the plain track to the next switch; a track is
  free when no tile is reserved, and a train counts as leaving only if it is alone on a track (short
  trains share platforms). After 30 calendar minutes at the `P` (1/8 month without the calendar)
  the look goes through all stations, so the rule never holds everyone up by itself.
  Only tracks the train in question can use count as free (`count_free_tracks` with platform needs and
  length, since 2026-12-02): stopping there, at least its length in platform tiles of the type it needs
  (`get_platform_needs`, so goods ramps are no track for a passenger train); passing, any track. The
  newcomer's own needs at X decide whether X has a track left, each train's needs at its next station
  (`get_section_after` now also gives the schedule entry it stops at there, or none) whether it can go
  on. Uherský Brod (line 341): three passenger tracks and two goods ramps (`Asfaltova_nakladaci_rampa`),
  Hradčovice two tracks; the ramps made Uherský Brod look free for good, so R 890 took its last passenger
  track while Hradčovice held two eastbound trains waiting for it, and 9 trains stood for good (the
  "Trains are locked up" check asks the same count, so it could not see the lock either). Kunovice has two ramps as well.
  Replayed from the owner's autosave of 1 Dec, the old build locked the line within two hours, the new
  one ran 320 minutes with no train stuck there.
- Bay platforms (plan 3.10, no save change): a platform whose track ends in a buffer stop (or a
  depot) before any switch or station boundary (`is_bay_tile`) is used only by trains that turn back
  there (`reverses_at_stop`: the way on to the next stop starts back the way the train came, judged
  from the last switch before the stop when the stop itself is a bay, and only if the way on from there
  runs over another platform of the stop: a train out of a depot on a spur at that switch turns back;
  the platform the way on ends on does not count, so a next stop in the same station, e.g. metro C at
  Háje: arrival, bay, departure platform, is turning back).
  `is_platform_suitable` refuses bays to trains that run through (`bay_search` 1, also a clicked bay; a
  station with only bays is not restricted, and tram or road stops of the halt are no through
  platforms). A train planned into a bay is refused it only while some other platform of the halt can
  be reached from where it chooses, taken or not and however short (`can_enter_without_turning` with
  `stop_any_length` in `setup_bay_search`); if none can, it takes a bay rather than wait at red for
  good. A train turning back keeps its planned platform when free, else searches bays first
  (`bay_search` 2), then any track; stock choose search and `find_station_track` alike. In the last
  free track rule a free bay counts only at a station of bays only, or in `station_can_release` for a
  train that comes back from that station. Directed bays: no platform choice takes a way in that runs
  through the station the other way first (`turns_round_through`; a bay facing away, or a track from
  the far side, reached by U-turning over the far throat); a clicked stop reached that way is refused
  too unless the halt has no other way in, taken or not (`can_enter_without_turning`, `turn_probe`).
- Stops in a station's throat (no save change, 2026-12-21): a `P` whose route ends at a stop with no signal and no
  station boundary between them (`ends_at_stop_before_signal`) looks at the next schedule leg from that stop
  (`get_leave_boundary_after_stop`, a route search, so in a step like the stock long-block signal); if that leg leaves
  through a station boundary before any signal that applies, the section starts at this `P`: the line up to the next
  station must be free, a track there is claimed, and the train keeps its section record while it stands at the
  stop. Čachovice (line 062, S31 Os062/Os064 and R22): track 2's platform lies between the `LT` 2966,1741 and the
  station's `P` signals at y 1749, so a northbound S31 passes its `P` 2966,1749 before it stops and then meets no
  signal before the single track to Luštěnice. That `P` was an ordinary signal: Os 6050 stood on track 2 with
  nothing claimed, Luštěnice let R 1188 onto the line, R 1188 had claimed track 1, whose only way in from the north
  runs over track 2, and each waited for the other (Os 8538 behind them at the `P`). Two more rules come with it:
  - A train standing at such a stop holds none of the line's tiles until it leaves, so a `P` also treats the line as
    taken while another train holds the section from the far end (`get_opposite_section_holder`: section from our
    entry boundary to our leave boundary; not a train turning back towards that boundary). Without it a train could
    enter from the other end, and with block posts both trains entered the line and met at the posts.
  - A claim reserves only the claimed track, not its way in (`claim_path`). No track choice (planned or searched,
    at a `P` or an `LT`) now takes a track lying on another train's claimed way in (`on_claimed_way_in`): a train
    following a passing train claimed track 2 to stop there while the passing train's way to the through track ran
    over it, and both waited for good.
  Layout `tests/layouts/throat_stop.inc` (Čachovice turned, north to the west). Scenarios: `throat_stop_cross` (the
  owner's lock; fails before: 10 and 5 stops in 6 hours), `throat_stop_leave` (the train from the throat stop left onto
  the line with nothing claimed while the next station was full; fails before: 5 and 3 stops), `throat_stop_blockpost`
  and `throat_stop_claim` (each fails with its rule taken out). On a copy of the owner's save of 21 Dec (lock undone first):
  in 2.5 game hours both northbound S31 calls took their section and a Luštěnice track at the `P` 2966,1749 and left
  Čachovice in the same minutes as on the old build; 6 game hours ran no slower (319 s against 324 s).
- Track ahead rebuilt (no save change, 2027-01-01): a `P` (and a signal acting as one) first checks that the train's route
  still has track on every tile, each joined to the next (`is_route_connected`). If not, the train gets a new route there
  (`suche_neue_route`; still driving, it comes to the signal first). Before, a tile without track counted as a line that is
  not free (`SECTION_WAIT_LINE`), so the train waited for good, and the trains that let the longest waiter go first waited
  for it. At other signals a train drives up to the gap and is routed again there. Němčice nad Hanou: the throat east of it
  was rebuilt (`LT` 5132,3114 moved to 5133,3113) while R 1121 was on its way; R 1122 beside it and Os 23822 at Kojetín
  showed "Letting a train from Vyškov na Moravě through" with the line empty. Scenario `rebuilt_track`.
- An `LT` is needed at both ends of a single track. A `P` from which the way meets no `LT` of its own station is an ordinary
  exit signal: the train claims no track at the far station and can stand outside it while every track there holds a train
  waiting for the line (Brno to Chrlice, 2027-01-01: no `LT` at the Brno end).
- Lock warning: a train waiting 30 minutes for a track (`check_section_lock`) checks the same way
  whether the stations are really locked and posts one message naming them ("Trains are locked
  up at ..."). What still locks: more trains than a group of stations can hold, e.g. trains coming
  out of a depot inside a station; timetable, fewer trains or more tracks.
- Block posts (hradlo, savegame 122.10, plan 3.11): signal flag `BLOCK_POST` (makeobj
  `is_blockpost=1`, owner's objects `VZ-Signals-D1-New-AH` and `VZ-Signals-D1-Old-Hradlo`, test
  placeholder `BlockPost` in `tools/fork-signals`), one-way like `P`, placed as a pair on the open
  single track. A train that gets green at a `P` in section mode keeps a section record
  (`convoi_t::section_from`/`section_to`, the boundaries it leaves and enters, saved, cleared at that
  `LT`, depot, deletion); only then does a post stop it (`is_stop_point`, `is_block_post_clear`:
  reserve the next block). `signal_applies` is false for posts, so every search ignores them, and
  trains without a record (stock/long-block/depot exits, old saves) hold the whole line as before.
  At a `P` the line up to the first post must be free; beyond it only trains `may_follow` accepts
  (same `section_to`, claim held at that boundary; a train turning back at a halt on the line only
  once it has turned, i.e. the rest of its route enters that boundary); the follower
  claims its own track (last free track rule unchanged). A train partly past the far `LT` is not
  followed. Trains from a junction on the line into the same `LT` follow each other too.
  `find_partner_at` does not wait for a partner behind us in the same section (it may wait at the
  post for us). The record is cleared at the `LT` before reserving into the station. Block 1 must
  hold the longest train.
- Longest waiter first (plan 3.12, every single-track line): a train about to enter at a `P` waits
  ("Letting a train from X through", `SECTION_WAIT_YIELD`) while another train still standing at its
  signal has waited `block_yield_minutes` (simuconf, default 10, saved) for the line itself
  (`SECTION_WAIT_LINE`, not for a track), started first, and would enter through our exit boundary or
  leave through it with the tile that stops it on our way (`section_wait_tile`, so not a train
  blocked on another branch) or into the same station boundary as we do (the tile may be in our
  station's throat, off our way, e.g. a train coming in over the other platform's switch). A tile off
  our way held by us or by a LOADING train does not count, at either end (it could not go first)
  (`yields_to_waiting`, loops over all convoys only when a train is about
  to get green or is yielding). A follower that cannot claim waits as `SECTION_WAIT_TRACK`. Not after it waited 4 hours more, except followers never go while one waits
  at the other end. `section_wait`, its start and boundaries are saved (122.10); `drive_to`, depot
  and deletion reset them. Saves for < 122.10 leave the posts out (`objlist_t::rdwr`; an older exe
  would make the pair one-way and close the line). `roadsign_t::rdwr` sets `dir` only when loading,
  so writing a 0.122.0 copy no longer turns the live `P` two-way.
  Tested headless (pak128.cs, placeholder post as an add-on): following, two posts, turners in
  either block, long dwell in block 2, coupling in both orders, a junction in block 2, save/load,
  downgrades; the 33 earlier rail scenarios unchanged except for ordering by the fairness rule.
  Export: `waiting_for.reason` `block_post`, `yielding` (with `halt_id`).
  The station in "Letting a train from X through" is where the waited-for train stands
  (`get_waiting_station`): where its route starts, its front, its rear, else the first stop on its way before a station
  boundary. Before 2026-12-21 only the first two, so a train at a platform signal off the platforms (Os 8538 at
  Čachovice 2966,1749, its route from elsewhere) showed "?". Scenario `waitstation_off_platform`.
- Entry signal aspects (no save change, display only): an `LT` object with 8 images (red, green)
  or 12 (red, green, yellow; 16/24 add a set for catenary) is drawn as an entry signal
  (`roadsign_t::shows_aspects`, still a road sign, not a traffic light: `is_traffic_light` excludes
  station boundaries); a choose signal with exactly 12 images gets yellow too (`has_yellow_aspect`;
  pak128.cs's 20/24-image choose signals keep the stock layout). `rail_vehicle_t::update_boundary_aspect`
  sets an `LT` from the train that reserved its tile (let in: its reserved way; coming with a claim
  at this `LT` and not waiting: its claim), else from the nearest train holding a claim there, else
  red; called from `set_claim`/`release_claim`, after `is_station_boundary_clear`, when the last
  vehicle leaves the tile, on unreserving it and in `convoi_t::finish_rd`. So it turns green when
  the train gets its `P` at the previous station, red while it waits at the `LT` and after it.
  A choose signal gets its aspect after `is_choose_signal_clear`. Yellow (`get_way_aspect`):
  simuconf `yellow_aspect_rule` 0 (default, `env_t`, not saved) = a stopping train goes to another
  platform than its schedule stop (`reaches_stop_platform`); 1, and trains that do not stop at the
  end of the way = it takes a switch to the side (`takes_diverging_switch`, a turn at a tile with
  3+ directions, zigzags of a diagonal line excepted). Nothing reads the state for driving. The
  state byte is saved as for every road sign and kept on load for these signs. Art: the D1
  `VZ-Signals-D1-{New,Old,Dwarf}-LT` and `-Choose` objects of the pakset (two yellows on New/Old).
- Held at the platform (no save change): a train starting from a halt whose first stop point on the
  route is a `P` applying to it, reached over its own track (no switch, crossing, depot or other halt
  in between, `rail_vehicle_t::get_platform_exit_signal`; the head may stand on the `P` tile), asks
  that `P` (`is_signal_clear`) from its stop position in the CAN_START branch of `can_enter_tile`
  instead of creeping up to it. Red: it stays there in CAN_START with `convoi_t::platform_hold`
  (not saved, cleared at every poll, set again while red) and keeps boarding for the next stops it
  loaded for (`load_while_held`: `leaving_halts`, vehicles on halt tiles only, seats then standing if
  allowed, never overcrowded, capacity statistic corrected); if that filled it, `mark_missed_after_hold`
  flags who is left at the real start. Other trains leaving first may take over its boarded passengers
  (`take_boarded_passengers` also scans held trains, departure unknown = "we are sooner"). Not while
  leaving a depot or handing the platform over after uncoupling (`may_hold_at_platform`). Displays:
  "Held at the platform, boarding (62%): <section reason>" or "...: Exit signal red" over the train and
  in the convoy window (`append_wait_reason`), route bar "waiting", the stop's departure board lists
  it "(held at the platform)" (`add_held_departure`, it left the stop by its schedule), export
  `waiting_for.held_at_platform` and reason `exit_signal`. Trains whose first stop point is not such
  a `P` behave as before.
