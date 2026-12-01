# Overtaking at choose signals (fork feature)

Stock rail choose signal: a train whose next stop lies in the choose area picks a free platform; a train
that meets an end-of-choose sign (or a second choose signal) before its stop treats it as a plain signal.
The fork adds one case to the second: when the plain reservation fails, the train is not stopping in the
area and it meets an end-of-choose sign first (`rail_vehicle_t::get_choose_detour_end`), it may take any
free track through the area to that sign, if the train in its way is standing (`is_standing()` or
`is_waiting()`) or running but stopping at a station on its path through the area. A running train that
does not stop there is never overtaken. `reserve_choose_detour` searches from the signal tile over
unreserved track only (`detour_*` members switch `check_next_tile`/`is_target` into that mode), must
reach the end-of-choose tile from the planned side, at most 1.5x the planned length + 4 tiles. It then
reserves the detour through all its signals plus the block after the sign in one `block_reserver` call,
and only on success swaps it into the route (rest of the route unchanged); otherwise the signal stays
red. A schedule waypoint inside the area disables it, one beyond does not. The search runs in `step()`,
so a train approaching the signal brakes for it and pauses there for one step (`restart_speed = -1` keeps its speed).
No save format change: after loading, the train re-reserves along the saved detour route. Layout: choose
signal as the entry signal, end-of-choose sign after the exit switches where the tracks rejoin. Tested
headless on pak64 (standing, running-stopping, running-through, both tracks taken, exit blocked,
save/load mid-detour, waypoints) with a throwaway harness; re-verify in the Windows game.

Stepping aside (no save change): a stopping train at a choose signal whose planned platform lies on
the way of a train that will pass it there takes a free platform off that way instead, so the fast
train runs straight through on its main track (`get_overtaker_ways`, `is_choose_signal_clear`). Such
a train is running (a train standing at a stop has no route past it yet), has our signal tile and our
next tile ahead on its route, then an end of choose or the next signal that applies with its route
going on (it does not stop in the area), and reaches it before we would leave: our arrival plus the
maximum wait (with a minimum load; a month without one) or the timetable slot, plus `passing_hold_minutes`; needs the
calendar. Its way from the signal to there must miss every tile we would stand on. A candidate must
also be a track of our direction (`leads_back_to_overtaker`): every branch walked forward from its
stop position, never back towards the entry, runs back into that train's way or its next 128 route
tiles, or ends; a one-way signal or `LT` against us, another halt or 128 tiles means the other
direction's main track of a double-track station, which is never taken. Types, bays, the way on and
the shortest-fit rule apply as before. Nothing off its way free: exactly as before (planned platform,
then any), and the train overtakes through the other track. The search needs a step, so such a
train pauses at the signal for one. Tested headless (pak128.cs): main plus loop, a ladder with two
loops, double track with crossovers only (keeps its main), express too far behind, timetable dwell
alone, loop taken; the 33 rail regression and 12 overtaking scenarios unchanged.

Keeping a track for the other direction (no save change, 2026-10-13): at a choose signal, a train
(stopping, or passing through on a platform track up to its `P`) may not take a track of a station
when afterwards fewer than one track would stay free or held only by trains leaving the other way,
while a train comes in from the side we leave by and will run on through the station (leave by the
other side). Without it a double-track pair of stations locked up: Brno-Židenice held four southbound
trains (one only passing on a platform track), Brno hl.n. trains for the north, both lines between
queued. `rail_vehicle_t::keeps_track_for_other_side` (cached a minute per train) /
`check_track_for_other_side`: only when at most one track is free (`count_free_tracks`; short trains
share tracks, so also at none); sides are directions along the platform axis (a straight platform
tile's way) of the way out over the station tracks (`get_station_tracks`), from the route or, for a
train that stops there, its next leg (`get_leaving_side`, `calc_leg`, any track); trains coming are
those whose route enters the station within 160 tiles, and trains standing at a stop near by whose
next leg does (that is how the Brno ones came: loading at the station before); one whose way out runs
over the tiles we would stand on while held does not count (it could not leave the track kept for it). Route searches need a
step, so a train that could be held pauses at the signal for one (as stock does for a platform
search). Held: red, `SECTION_WAIT_LAST_TRACK` with the halt ("Keeping the last track at X free"),
let go after 30 minutes of it, cleared when the rule lets it in (`may_take_last_track`). Tested
headless on a rebuild (two 3-track stations on a signalled double track, turning loops with halts at
both ends, locals stopping and expresses passing; 5 mixes of 10-16 trains): base locked in all within
1-2 hours, new ran 8 hours in all; the 39 regression scenarios byte-identical but `bay_t5` (a train
pausing a step at a choose signal, same outcome). About 4 % slower on the owner's game.
