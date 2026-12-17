# World calendar (fork feature)

`minutes_per_month` in simuconf.tab (saved with the game, 0 = stock) puts a realistic clock on top
of the game months: `karte_t::get_calendar_minutes()` / `get_calendar_date()` in `simworld.cc` are
the single source for the status bar clock (`simintr.cc`), the day/night cycle (`display/simview.cc`),
the seasons (`recalc_season_snowline`, switchable with `calendar_seasons`) and the JSON export. The
economy still runs on game months; the status bar shows the game year next to the calendar date.
Schedule stops carry `waiting_time` in calendar minutes (savegame 122.1, `schedule_entry_t`), which
wins over the stock `waiting_time_shift` fraction when set. Saves written by the fork do not load in
the stock 122.0 exe; use `tools/windows/steam-fork.sh downgrade` for that.

Timetable (savegame 122.2, offsets list 122.4): a stop entry may have `departure_interval` and
`departure_offset` in calendar minutes, plus up to seven `extra_offsets` for lines that leave
several times per cycle (every 60 at 1, 11, 31, 41). Slots are `cycle * interval + offset` counted
from midnight, and stay open for half the gap to the next slot (`simline.cc` slot helpers,
`schedule_entry_t::get_departure_offsets` gives the sorted list), or for `departure_window` minutes
when set (savegame 122.9, `WINDOW_AUTO` = half the gap, `is_slot_open`; e.g. S6a and S6b every 60
but 30 apart need 15). The dialog keeps the single offset input and adds an "Also at (min)" text
field for the extras and a "Leave up to (min late)" row that shows the automatic value with "(half
the gap)" until set; changing the interval resets it to automatic. The entry list shows a set
window as `[1h+30' late 15']`, the export as `departure_window` (null = automatic).
The schedule dialog (convoy and line) keeps the current entry's settings in tabs above the always
visible entry list: Scheduling (timetable, calendar only, the default), Loading (full load, wait
time and the crowding checkboxes of the whole schedule), Coupling (rail only); the return ticket
button sits in the Add/Insert/Remove row. Beside it Duplicate
(`schedule_t::duplicate_entries`, all transport types) appends a copy of all entries with their settings (up to 127
entries; each copy has departure slots of its own). Both ask first (`confirm_frame_t` in `gui/messagebox.*`: Enter or
the named button does it, Esc or Cancel not; scenario `confirm_dialogs`). Every minute input has a "= 1h30" label (`show_minutes`). A convoy leaves only when its loading rules are met (minimum load or
maximum wait, unchanged) and a slot is open that no other convoy of the line used at that entry
(`simline_t::take_departure_slot`, `last_departure_slot` saved with the line; a schedule edit
keeps it, and the missed couplings, for the entries that stayed: `keep_slots_across_edit` matches
old and new entries as the longest run of the same stops in order, and resets an entry whose
interval or offsets changed); among ready convoys the earliest arrival goes first
(`convoi_t::arrived_before`, the same tick goes by convoy number). A train that got its slot but still
stands at the platform or before its exit signal (held for the single track, a passing train, ...) goes
first too (`convoi_t::departing_entry`, `is_leaving_stop`, not saved): the next train of the line there
books no slot and boards nobody until it moves, and a slot that begins while it stands is booked for it
(`book_slots_while_held`, from `step`), so the next train takes the slot after that one instead of
leaving right behind it. Not when its way out runs over the tiles of the waiting train
(`is_way_out_over`, e.g. a far-side platform whose exit crosses another platform): that one goes first,
as before. Fork saves keep `arrived_time`
also at stops without a waiting time (stock wrote a dummy there, so every train waiting at such a
stop came back with one tick); a slot already in `last_departure_slot` is never booked twice. On a new line (tool `c` and the
depot's new line call `fresh_slots`; a line made empty in the GUI gets it with its first schedule) the first train at
each entry never leaves late: it takes only a slot it already stood there for and that came after the line was made,
else it waits for the next whole slot (`is_full_slot`; the entry's `last_departure_slot` is -2 - that minute,
`fresh_slot_mark`, saved as before). A train that left a timetabled stop of the line in a slot
(`convoi_t::get_anchor_entry`, `get_anchor_slot`) also takes a slot that opened before it came, if that slot is not
older than the one it left in: it is late for real, as on a running line (the owner, 2026-12-03: a new bus line left
on time, came 2 minutes late to the next stop and waited there a whole interval; scenario `timetable_first_late`).
An older slot was never meant for this trip, so it waits for its own (`timetable_first_dwell`); a train from the
depot (anchor 255) keeps the whole-slot rule everywhere. Edits keep that for entries that stayed, and give changed entries a new mark only
while no train of the line has left anywhere; edits of a running line reset changed entries to -1 as before (an
edit-wide version waited a whole interval too often). Convoys without a line and
convoys with `no_load` ignore the timetable. The schedule dialog shows the two inputs only with the
calendar on and greys them out for line-less convoys; the entry list appends "(every N min, +M)".
A convoy that arrived after another convoy of its line at the same entry only unloads until
that one has left (`count_earlier_waiting`), so passengers board the train that leaves first;
the convoy window shows "Departure: HH:MM (in N min), K ahead" from `get_planned_departure`.
Below it, "Delay: N min" or "On time": how many minutes after its slot the convoy left the last
stop with a timetable (`convoi_t::departure_delay`, set where `hat_gehalten` books the slot, i.e. at
the end of loading; a coupled joined train counts from its own line's slot, or takes the primary's
delay when its entry has a timetable but no free slot). From then until it passes the first signal or
station boundary after the stop (rail; other convoys until they move, everyone at the latest on
arrival), the time it stands still is added (`departure_pending`, `departure_standing` counted in
`sync_step`, `finish_departure_delay` from `rail_vehicle_t::leave_tile`): held at the platform by a
red exit signal, waiting for a passing train, red at the exit signal. Stops without a timetable keep
the delay and add their standing time the same way (from the end of loading), so it only goes down
at a stop with a timetable. The window and export show it growing while the train stands; a save
writes it with that time (the count itself is not saved). Only a
new schedule with other entries or a line change clears it (`set_schedule`,
`check_pending_updates`). Since only an open slot can be booked, it stays within the departure
window except when running late after a missed coupling. Saved (122.11), export and viewer
`departure_delay`. The row is hidden while the departure row is shown. It shows up to 1 min as "On
time" (the value stays exact), and "Missed its slot" instead (on the departure row as ", missed its
slot" when that one is shown) while the convoy waits at a timetabled stop whose last slot has closed with no train
of the line leaving in it (`simline_t::is_last_slot_missed`, `convoi_t::has_missed_slot`; not for
a train running late or holding a slot for its partner, nor before the line's first departure there,
nor for a train with an earlier-arrived train of its line waiting at that stop: the slot was that one's).
A train that came after the window cannot tell late for that slot from early for the next, so with
more slots than trains every unused slot counts, e.g. one train on a 20 minute timetable shows it
until the next slot opens. `book_departure_slot` only moves `last_departure_slot` forwards (a train
that held an older slot for its partner used to make a later, used slot look free).
Own slots (2026-12-17, `simline_t::is_own_slot`, used for the slot a train takes, its planned departure and "Missed
its slot"): a slot is `offset mod interval`, so a long window let trains take a slot of an earlier trip and stand a whole
interval somewhere else. Two rules, for every line type, from the slot the train left its last timetabled stop in
(`convoi_t::anchor_entry`, `anchor_slot`, saved since 122.13), not for a train from the depot or after a new schedule:
- A slot at or before that one is never this trip's, whatever the window (S99 at Benešov, S45 at Kladno, RJ2 at
  Budapest and Bratislava: a slot that opened before the train left the stop before was still open when it came).
- At a Terminal stop of a line with a hidden interval, a train that comes after a slot opened and would leave in it
  later than the delay it brought (its departure delay with the standing on the way, plus 1 minute) is early for the
  next slot. Hidden intervals (`simline_t::get_hidden_intervals`): (trains of the line x interval - the gaps between
  the offsets of its timetabled stops in order, a gap of 0 counting as a whole interval) / interval; 0 unless every
  timetabled stop has one offset and the same interval. S9 every 30 with 8 trains has gaps of 210 minutes, so one
  interval is hidden: at Milovice a train 5 minutes after :33 waits for :03 (as the sheet plans) instead of leaving and
  standing 30 minutes at Praha-Vysočany. With no hidden interval a late train leaves late, as before.
Late trains with delay still leave late, coupling holds and late running after a missed coupling are not affected.
More or fewer trains than the sheet planned change the hidden intervals: a spare train then waits an interval at a
Terminal stop. Measured on a copy of the owner's autosave of 17 Dec (12 game hours, 63 rail lines matched to their
sheets): stretches with a slot of another trip 30 -> 14; the rest are train counts (S65, S75, R41) and sheets not yet
typed. Scenarios `timetable_slot_before_anchor`, `timetable_terminal_hidden`.
The label over a train (`show_vehicle_states`, `vehicle_t::display_after`) shows the same texts:
loading plus coupling wait or late running plus departure, and at a signal the passing-train or
single-track reason instead of "Waiting for clearance" (`convoi_t::append_departure_text`,
`append_wait_reason`, shared with the convoy window).
The stop departure boards list the timetable slots (see "Departure board").

Stop types (savegame 122.3, `schedule_entry_t::stop_type`): Regular, Terminal (everything off,
then load; transfers allowed, nothing rides through), All off (everything off, no loading), Only
load (no unloading, the planner never routes cargo to it), Only unload (no loading, the planner
never routes cargo from it), Hold (122.5: no loading or unloading, the planner ignores it, cargo
rides through; a stop only to let passing trains overtake, see below). The rules live in the helpers on `schedule_entry_t` (`loads`,
`unloads`, `rides_through`, `plans_arrival`, `plans_departure`); `haltestelle_t::rebuild_connections`
applies them when it walks a schedule: a Terminal or All off entry blocks the walk, so no edges are
added until the next entry of the home halt, which is what stops the planner from routing anyone
through a terminus (A-B-C-E, then E-D-B-A: nobody boards at B for D, they change instead).
Every route must come from those connections. The stock return trip did not: `search_route` gives the
return packet the forward trip reversed, so a stop served one way only got return passengers for a stop
it has no connection to, which no vehicle there loads (Ostrava, Vrbina 2026-10-25: line 52 stops there
northbound only, return passengers "to Křižíkova" waited for good and filled the stop). `simcity.cc` now
checks it (`haltestelle_t::can_leave_for`: the next stop is one of the stop's connections) and searches the
return route from the return stop otherwise; vehicles with stale cargo after a schedule change
(`remove_stale_cargo`) give it a next stop only at an entry that unloads. The route search goes on only
from transfer halts, and stock calls a halt served by one line none, so no route ever went through a
terminus only one line serves (Vrbina had no route south via Paseky, line 52's All off terminus): a halt
with a Terminal or All off entry in a schedule now counts as a transfer halt (`changes_here` in
`rebuild_connections`).
`convoi_t::hat_gehalten` applies them when stopping. The schedule dialog shows the type as a
lettered badge in front of each entry row; left click cycles forward, right click back. A single
terminus entry with a timetable is Terminal; a bus station with arrival, waiting and departure
tiles of one halt uses All off on the arrival tile and Regular on the rest. Road schedules may use
Hold too (bus layover, see below); the passing-train logic of Hold stays rail only.
