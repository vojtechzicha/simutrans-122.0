# Platform types, Hold and waiting for passing trains (fork feature, savegame 122.5)

All rail only, in `vehicle/simvehicle.cc` unless noted.
- Platform types: a train stopping in a choose area only takes platforms whose station building
  enables what it carries (`get_platform_needs`: passengers or mail need PAX|POST, anything else WARE;
  no capacity or a Hold stop = any; a station without such a platform on that track long enough for
  the train, counted as suitable tiles in a row, = any). Every
  tile the train stands on must suit (`is_platform_suitable` in `is_stop_position`); an unsuitable
  planned platform is searched away even when free (`is_planned_platform_suitable`).
- Hold stop type (H badge): see Stop types. The train leaves right away unless it waits as below.
- Waiting for passing trains: in `can_enter_tile` for CAN_START, a train at a halt inside a choose
  area (an end-of-choose sign ahead on its route before any choose signal) waits while
  `get_passing_train` finds a train that runs past that end-of-choose sign in the same direction,
  entered the area through a choose signal, is not itself standing at a stop in the area, and would
  reach the sign within `passing_hold_minutes` calendar minutes at its top speed (the departure
  board's tiles<<20/speed estimate). Passenger or mail trains wait only for passenger or mail trains.
  It stops waiting when that train is through, after `passing_hold_max_minutes` at the stop, or at once
  when any train stands at red (speed 0) at a choose signal leading into this halt or through this
  area (it could not get past, so waiting would only block it). The state lives in `convoi_t`
  (`passing_hold_for/_since/_released`, not saved), the convoy window shows "Waiting for X to pass".
  The departure slot of a timetable is taken before (end of loading), so a held train leaves late but
  keeps its slot. Settings in simuconf.tab, saved with the game (defaults 5 and 20, needs the
  calendar: without it `calendar_minutes_to_ticks` is 0 and nobody waits).
  Mixed layouts (Blažovice: single-track lines in through `LT`s, double-track exit with an `E`): a
  train entering the area through a station boundary that applies to it counts as passing too, if it
  holds a claim there, has that `LT` tile reserved (close to it the claim turns into a reservation) or
  is past it, and its way to the `E` does not run over the tiles the waiting train stands on. A train
  standing with a section wait for a track at this halt (TRACK, LAST_TRACK) also ends the wait. A held
  train clears its section wait (else a train at the signal ahead yields to it: `yields_to_waiting`).
  The `E` must come before the second signal after the stop (the walk stops there: at Blažovice the
  dwarf signal at 4752,3427 stands in front of it). No waiting at a single-track exit (own `LT` as the
  merge point was tried: it hands the line to opposing trains and everyone loses in two-way traffic).
- Hold marker (convoy and line, `convoi_t::hold_marker` / `simline_t::hold_marker`, tool commands
  convoy `h` and line `h,id,0|1`, buttons in the convoy window and line management): at a choose
  signal of an area it passes without stopping, a marked train whose passing train is coming
  (same finder, which must still have our signal tile ahead) takes a free platform of any of our
  halts before the end-of-choose sign, first off its planned way (`reserve_hold_platform`,
  `hold_search` 1 then 2). The platform must lead on forward to that end-of-choose sign
  (`has_onward_path`: a second search over any track, reserved or not, since the passing train may
  already hold part of it); a bay or dead-end platform is excluded and the next one tried, up to four
  per pass. Then it sets `convoi_t::hold_divert` (saved). Arriving there
  (`ziel_erreicht`) is no schedule stop: it goes to ROUTING_1, gets a new route to its unchanged next
  stop, and waits as above. `drive_to` clears `hold_divert`. No diversion while a schedule waypoint
  is pending (the new route would skip it). It diverts only when a passing train is actually coming,
  not at every station.
Tested headless on pak64 with the throwaway harness (split platforms, Hold stop, local waits for an
express, local ignores fast freight, freight waits for freight, both tracks held and the express stuck
at red releases both, marked convoy and marked line divert, save/load mid-diversion, 20 minute limit,
no hold outside a choose area, plus the earlier overtaking cases).
