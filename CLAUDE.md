# Simutrans 122.0 — personal feature fork

Fork of Simutrans at the 122.0 release (SVN r9274). History starts fresh: the root commit (tag
`122.0`) is the pristine upstream source, everything after it is this fork's work on branch `main`.
Goal: add and update game features for the owner's own Windows install. Not intended for upstream
unless explicitly asked.

Remotes: `origin` is github.com/vojtechzicha/simutrans-122.0 (push here). `upstream` is the official
github.com/simutrans/simutrans clone, kept locally for reference only, never pushed to or merged:
`git log upstream/master -- <path>` shows how a file evolved after 122.0, and
`git show b4089f540:<path>` is the upstream 122.0 version of a file.

## Layout (only the parts that matter for feature work)

- `simworld.*` (`karte_t`) — the map and main game loop; `simmain.cc` — startup, args, dialogs.
- `obj/` — everything placed on a tile (`obj_t` subclasses: vehicles, buildings, trees, signals).
- `vehicle/`, `simconvoi.*`, `simline.*`, `simhalt.*` — convoys, lines, stops.
- `gui/` — dialogs (`gui_frame_t`), `gui/components/` — widgets. Read `documentation/about-the-code.txt`
  before touching the UI: use `add_component`, `add_listener(this)`, `action_triggered`, and the
  spacings from `gui/gui_theme.h`, never fixed pixel numbers.
- `dataobj/` — settings, translator, loadsave, schedules. `descriptor/` — pak object descriptors.
- `bauer/` — builders (ways, bridges, buildings, vehicles). `player/` — players and AIs.
- `sys/` — platform backends. `simsys_s2.cc` is SDL2 (used on macOS), `simsys_w.cc` is GDI
  (the usual Windows build). `display/` — software renderer.
- `script/`, `squirrel/` — scenario/AI scripting. `simutrans/` — runtime data dir (config, text, pak).
- Build files: `Makefile` + `config.default` (untracked, ignored), `Simutrans.sln` and the
  `*.vcxproj` files for Windows, `nsis/` for the installer.

## Build and run on macOS (test only)

```
make -j12 && rm -f simutrans/simutrans && cp build/default/sim simutrans/simutrans
cd simutrans && ./simutrans -use_workdir -objects pak
```

- Remove the old binary before copying: overwriting it in place keeps the stale code-signature cache
  and macOS kills the new binary with SIGKILL (exit 137) at start.

- `config.default` uses `BACKEND=sdl2`, `OSTYPE=mac`, `AV_FOUNDATION=1`, `USE_FREETYPE=1` and
  `FLAGS = -I/opt/homebrew/include` (the code includes `SDL2/SDL.h`; `sdl2-config` alone is not enough).
- Homebrew `sdl2` is sdl2-compat over SDL3. With `SDL_WINDOW_ALLOW_HIGHDPI` it reports mouse
  coordinates in Retina pixels, so every click missed. The flag is commented out in
  `sys/simsys_s2.cc`; keep it that way. Rendering is unchanged (the game draws a 1x texture).
- Trackpad: sdl2-compat sends many wheel events with integer `y == 0` (only `preciseY`), which stock took
  for wheel down (a swipe to zoom in zoomed out in between); `simsys_s2.cc` sums `preciseY` instead.
  SDL2 has no pinch, so `sys/mac_gestures.mm` (SDL2 on macOS only, `MAC_GESTURES`) installs an NSEvent
  monitor: pinch becomes wheel steps, and trackpad scrolls need 1.75 per step against 1 for a mouse notch.
- Touch screen (MacBook Pro M5 Pro, macOS 27, 2026-11-29): macOS emulates a mouse for one finger, but SDL3's view
  gets only the press and the release of a drag, and two fingers give nothing usable (a two-finger drag comes as
  magnify/rotate with a fixed location). `mac_gestures.mm` puts a `SimTouchRecognizer` (`allowedTouchTypes`
  Direct) on the window's content view: it gets every finger live, and macOS then stops emulating the mouse for
  touches (trackpad and mouse unchanged). `sys/touch_gestures.*` (portable) makes mouse events of them, read first
  in `internal_GetEvents`: tap = left click, one-finger drag = left drag (the press waits until the finger moves or
  lifts, and not within 60 ms, so a second finger never clicks), still 550 ms = right click, two-finger tap = right click; two fingers on
  the map = right drag (pan) plus wheel steps at their middle for every 1.3x of pinch (only once their distance
  changed 40 points and more than their middle moved, `PINCH_LOCK`: panning fingers close together zoomed every few
  moves; all fingers of one system event are moved before the gesture looks at them, `touches_done`), on a window
  (`win_is_window_at`) wheel steps every 24 points. While a finger is down `move_pointer` does not warp the cursor
  but rebases the reported pointer, scaled by -1/`scroll_multi`, so the map stays under the fingers.
  `SIMUTRANS_TOUCH_LOG=1` with `-debug 3` logs the events. Tried by the owner in-game; not testable with
  `tools/mac-test` (it can only fake mouse events).
- pak64 for 122.0 lives in `simutrans/pak` (ignored by git). No `revision.h` is checked in; the
  build generates it.
- Rail and road behaviour has headless tests (`tests/`, see "Tests" below); the GUI does not.
  GUI verification means building, launching, and exercising the change in-game.
  `tools/mac-test/` has helpers for that: `shot.sh` screenshots the game window and records its
  geometry, `wclick.sh X Y [left|middle|right]` clicks at content-relative coordinates, `click.swift`
  is the CGEvent tool behind it (build once with `swiftc`, binary is git-ignored). Read the
  screenshot with the image reader to navigate. See `tools/mac-test/README.md` for the SDL quirks
  (first click after focus is swallowed; a press needs a real cursor move before it).
- `simutrans/save/schedtest.sve` (ignored) is a saved game with one road line and a two-stop
  schedule (`testline.sve` has only an empty line); start with `-load schedtest` to test the
  schedule editor without building anything in-game. Saves also restore their open dialogs, so a
  schedule window that comes back with the save may hold an unsaved edited copy of the schedule.
- `-load NAME` looks in `<user dir>/save/`, which on macOS is `~/Library/Simutrans/save/` unless you
  pass `-singleuser` (then it is `simutrans/save/`). A save must match its pakset: the owner's
  pak128.cs saves need the pakset the Steam game uses, `Games/Simutrans/pak128.cs` in OneDrive (the
  add-ons are inside it); other pak128.cs copies lack them and the loader segfaults on missing
  objects (stock behaviour).
- On a Mac that also plays the owner's game (see below), `~/Library/Simutrans` is a link to OneDrive's
  `Documents/Simutrans`: always pass `-singleuser` to test runs there, or they load and write the
  owner's saves and settings.
- `./cleanup_code.sh` also rewrites include guards and trailing whitespace in files upstream never
  cleaned. Run it, then `git checkout --` every file you did not touch, so commits stay focused.

## Playing on a Mac

`tools/mac/mac-fork.sh` (`deps`, `build`, `install`, `update`, `status`, `run`, `uninstall`) builds a
release with its own `config.mac-release` into `build/mac-release` (the dev `config.default` stays as it
is) and installs `~/Applications/Simutrans Fork.app`: the binary, the tracked `simutrans/` data of the
built commit (`git archive`), `pak128.cs` linked to OneDrive's `Games/Simutrans/pak128.cs`, and
`~/Library/Simutrans` linked to OneDrive's `Documents/Simutrans` (a local one is moved aside), so the Mac
plays the same pakset and saves as the Windows PCs. The launcher warns (notification) when OneDrive's
`simutrans-fork.commit`, the Windows build, is not in the installed build; `update` pulls `main`
fast-forward and builds it. The Mac builds from origin, so the commit installed on Windows must be
pushed (`steam-fork.sh install` warns when it is not). First run on a Mac (2026-10-16, MacBook Pro M2 Pro):
deps, update and the app work; the owner's saves crashed on load until `searchfolder_t` sorted folder
listings like NTFS (NFC names, upper-cased, by UTF-16 unit). pak128.cs has ~1100 doubled objects and the
copy read last wins, so `readdir` order (APFS: hash order, NFD names) loaded other objects than Windows.
At start the game renames `autosave-pak128.cs.sve` to `temp-load.sve` and loads that (stock). Stock deleted
`temp-load.sve` first, so a session that ended without its save on quit (crash, force quit) lost the game at the next
start (it happened, 2026-11-29). The fork never deletes it (`take_last_game` in `simmain.cc`, renames only, nothing
copied): with an autosave, the old `temp-load.sve` goes to `save/backup/autosave-<pak>-previous.sve`; without one,
`temp-load.sve` of the same pakset is loaded again; if its load did not finish the last time (`temp-load.loading`
still there), it goes to `save/autosave-<pak>-crashed-<time>.sve` and the game starts without it (no crash loop).

## Save export and web viewer

`simutrans -load NAME -export FILE.json` loads a game with the normal loader, writes a JSON dump
(`dataobj/savegame_export.cc`, format described in `tools/saveviewer/README.md`) and quits; add
`SDL_VIDEODRIVER=dummy -nosound -nomidi` to run it headless on macOS. `tools/saveviewer/index.html`
is a standalone page that opens such a file (lines, stops, convoys, map, settings). Keep the JSON
keys stable: the exporter and the viewer are the two halves of one format.

Renaming in a save: `simutrans -load NAME -rename LIST.tsv -saveas OUT.sve` renames stops, lines,
convoys, players, cities, factories and markers through the rename tool (`dataobj/savegame_rename.*`,
format in its header: `KIND<TAB>ID<TAB>OLD NAME or *<TAB>NEW NAME`, ids and positions as in the JSON
export) and writes `LIST.tsv.result.tsv` with a status per row; without `-saveas` it is a dry run.
A row whose old name does not match, or that would give a stop the name of another stop (loading
renames duplicates), is skipped. On Windows `steam-fork.sh rename NAME|latest LIST.tsv [OUT.sve]`
copies the save to `save/backup/NAME-<file time>.sve` first and writes a new
`NAME-renamed-<date>.sve`, never over an existing file; `rename-dry` only reports.

Removing parking: `simutrans -load NAME -strip-parking same|near=T|any [-strip-keep FILE] [-strip-mail]
[-strip-free] [-strip-report FILE] -saveas OUT.sve` (`dataobj/savegame_strip_parking.*`, design and numbers in
`documentation/fork-station-reach-plan.md` section 6) removes the `parking_(catchemnt_area_ext)*` tiles that the
station far reach makes unnecessary. Never a stop position (a schedule entry, the tiles a longer convoy stands on
around one, a road choose sign's search, a standing convoy or a reservation) or a tile of a stop named in the keep
file (one name per line); the rest outermost first, while every house, attraction and factory keeps its stops
(`same`), keeps one and loses only stops within T tiles of the nearest one it keeps or gets (`near=T`, default 2,
both ways), or keeps one (`any`); passengers, mail only with `-strip-mail`, factory goods always the same stops. It
plans with a model of every customer's stops (compared with the game's lists before anything goes), removes through
`haltestelle_t::remove` (costs as the remove tool unless `-strip-free`), compares again and refuses `-saveas` on any
difference; without `-saveas` it is a dry run. The report (TSV) lists every parking tile (removed, or kept and why:
the customer with its stops now and without the tile), the stops that disappear (made only of parking) and every
customer whose stops change. Distances are doubles: `min()` takes int and once kept 144 tiles too many.
`steam-fork.sh strip-parking NAME|latest [MODE] [KEEP.txt] [OUT.sve]` backs the save up and writes
`NAME-noparking-<date>.sve` with the report next to it (`.tsv`), `strip-parking-dry` only reports, more switches
in `STRIP_OPTS`. A stripped game needs the far reach: not for the stock exe or a `downgrade` copy, and never lower
`station_far_reach` below the value it was stripped with.

## Windows is the real target

- The owner plays on Windows, through Steam, and Steam runs this fork (see the Windows section
  below). Anything touching input, windowing, sound or fonts must be reasoned about for
  `sys/simsys_w.cc` (GDI) too, not only the SDL2 path, and should be re-verified on Windows.
- Keep Windows build files in sync: a new `.cc` file must be added to the `Makefile` SOURCES list
  and to `Simutrans-Main.vcxitems`, or the Windows build silently lacks it.

## Tests

`tests/run.sh` runs the headless scenarios in `tests/scenarios` (layouts in `tests/layouts`) with the game's
`-forktest SCRIPT` batch mode and prints PASS/FAIL per scenario; details, the command reference and the list
of scenarios still to rebuild are in `tests/README.md`. The harness (`tests/fork_test_harness.cc`) is part of
every build, so it compiles with the code it tests. Scenarios build small worlds with the owner's pak128.cs
(`PAKSET`, default OneDrive's) and end in `expect` checks.
- Run `tests/run.sh` before committing a change to rail or road behaviour, and say in the commit what it gave.
- Every fix of a lock, jam or wrong choice gets a scenario that fails on the build without the fix (build the
  parent commit, `tests/run.sh -e THAT.exe NAME`) and passes with it. Keep scenarios in the repo, never only in
  a scratchpad: the earlier set of about 39 lived in Claude's temp folders and a cleanup deleted it.
- The work dirs (`TESTS_WORK`, outside the repo) link the pakset; remove them only with `tests/run.sh --clean`.

## Conventions

- Tabs for C++ indentation (`.editorconfig`). Run `./cleanup_code.sh` before committing to fix
  trailing whitespace and include guards. Keep the two-space style inside `if(  cond  )` parentheses
  that the codebase uses.
- Names: classes end in `_t`, methods are `snake_case` verbs with `get_`/`set_`/`is_` prefixes.
  Many identifiers are German (`karte_t`, `grund_t`, `planquadrat_t`, `bauer`); use the existing
  name for an existing concept, English for new ones. See `documentation/coding_styles.txt`.
- Use the project's fixed-width types (`sint32`, `uint8`, ...) and containers from `tpl/`
  (`vector_tpl`, `slist_tpl`, `hashtable_tpl`), not std containers, in game code.
- User-visible strings go through `translator::translate("...")`; add the English key to
  `simutrans/text/en.tab` (and other languages only if you can translate them).
- Debug output goes through `dbg->message/warning/error` and the `DBG_*` macros, not `printf`.

## Things that break silently

- **Savegame format.** Anything serialised in an `rdwr()` method changes the save format. Guard new
  fields with a version check (`file->is_version_atleast(...)` / `get_version()`), bump the
  version in `simversion.h` only deliberately, and keep old saves loading.
- **Network games** require identical versions and settings on all clients; changes to
  `simversion.h`, `settings.cc` or step/sync_step logic affect that.
- **`settings.cc` / `simuconf.tab`.** New settings must be parsed in `parse_simuconf`, saved in
  `settings_t::rdwr`, and given a sane default so old configs keep working.
- **Descriptors (`descriptor/`) and `makeobj/`** define the pak file format. Changing them means
  regenerating or breaking every pak set; avoid unless the feature truly needs new pak data.
- `sync_step()` runs every frame with exclusive map access and must stay cheap; slower work
  belongs in `step()`.
- **`min()`/`max()` from `simtypes.h` take `int`.** The owner's main game has a tick counter past
  2^31, so `max( 1u, welt->get_ticks() )` returns 1 there. Compare `uint32` ticks by hand, and
  subtract ticks as `uint32` before widening (`(sint64)(now - since)`).

## Git

- Work on `main` (or feature branches off it). Do not commit `config.default`, `build/`,
  `simutrans/pak*`, `simutrans/save/` or the copied binary; they are ignored already.
- Never push tags or branches from `upstream` to `origin`; the fork's history is meant to stay small.
- One feature per commit with a `ADD:`/`FIX:`/`CHG:`/`CODE:` prefix, matching upstream style.

## World calendar (fork feature)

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
button sits in the Add/Insert/Remove row. Every minute input has a "= 1h30" label (`show_minutes`). A convoy leaves only when its loading rules are met (minimum load or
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
`fresh_slot_mark`, saved as before). Edits keep that for entries that stayed, and give changed entries a new mark only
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

## Passing standing buses (fork feature)

Road vehicles (convoys and city cars) pass a convoy standing at a stop (`convoi_t::is_standing()`:
LOADING, ROUTING_1 right after loading, NO_ROUTE) regardless of bends, junctions or rail crossings
before or after it. Only the tiles alongside it must be free and not junctions/crossings, and the route
must go on at least one tile beyond it (`get_tiles_to_pass_standing` in `simconvoi.cc` and
`simroadtraffic.cc`, `vehicle_base_t::is_free_for_passing`). The overtaking lane is used only alongside
it (`overtaker_t::set_tiles_passing_standing`); the tile after it is checked like normal driving
(`is_passing_standing_last_tile`), so junction rules and `request_crossing` still apply there. A vehicle
may enter a junction when the car blocking its exit is a standing convoy it can pass. Choose signs first
search for a free stop tile beyond standing convoys (`road_vehicle_t::choose_pass_standing` in
`is_target`), then fall back to the stock nearest free tile. Moving overtaking is unchanged. Not saved:
a game loaded mid-pass finishes it like a stock overtake.

Reservations from behind (no save change): a road vehicle at a choose sign that finds no free stop
position (`choose_route`) takes the reservation of a convoy whose way to its reserved position runs
over the tile it stands on (`take_reservation_from_behind`: that convoy queues behind it and could
never get there first), unreserves it, clears that convoy's `target_halt` so it chooses again at the
next choose sign, and searches once more. Found in Ostrava-Svinov (2026-10-04): a stop with places on
both sides of the road and a choose sign on each; buses for the westbound side found the eastbound
places from the westbound sign, reserved them, drove round the block into the queue behind the first
bus at the eastbound sign, which waited for a free place for good (95 buses). The deadlock warning did
not see it (a wait at a choose sign has no vehicle in the way). Stock drops stop reservations on load
(`road_vehicle_t::set_convoi` restores them only for an empty route), so saving and loading also
cleared it. Tested headless on that save with reservations restored on load: stuck without the fix,
moving within 10 minutes with it.

## Overtaking at choose signals (fork feature)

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

## Platform types, Hold and waiting for passing trains (fork feature, savegame 122.5)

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

## Overtaking at single-track LT/P stations (fork feature, no save change)

The choose-signal overtaking above needs an end-of-choose sign; on single-track lines worked with
`LT`/`P` only, every section is one block, so a fast train used to trail a slower one for good.
- Hold (`rail_vehicle_t::holds_for_overtaker`, called in `is_platform_signal_clear` in section mode
  once the line ahead is free, before `yields_to_waiting`): a train that stopped in this station (its
  route runs from a halt to this `P` without a station boundary) or carries the Hold marker stays red
  while `get_section_overtaker` finds a train that leaves the station through our exit boundary
  without stopping and is in the station, holds or reserves a track here (its claim boundary, or our
  entry `LT` reserved by it), or stands at the `P` of the station before only because the line we
  left is not clear yet (`SECTION_WAIT_LINE`, the blocking tile ours or free). It must be at least as
  fast and either 15% faster or run through our next stop, carry passengers if we do, and its way out
  must not run over a tile we reserved. Capped by `passing_hold_max_minutes` per signal (clock kept
  while the overtaker changes); a train that finds no track here (`TRACK`/`LAST_TRACK`) releases it.
  State `convoi_t::section_hold_for/_since/_released` (not saved, cleared at green and in
  `drive_to`), `SECTION_WAIT_HOLD` keeps the wait seniority; the window and export show the same
  "Waiting for X to pass" / `passing_train` as the choose-area hold. Needs the calendar.
- Step aside (`get_station_overtaker_ways`, before `find_station_track` at the `P` for a stopping
  train): with such a train right behind (the same finder from the station we leave), its way through
  the next station goes to `overtaker_ways`; `find_station_track` then takes first only platforms off
  that way that lead back into it (`leads_back_to_overtaker`), else the planned one, else any.
Tested headless (line 062 rebuilt from the layout dump: Os062 overtaken at Veleliby, Čachovice in
both directions, Dobrovice and MB hl.n. depending on the gap, express 17-34 min faster; a marked
freight overtaken at Čachovice; a small loop/station layout where the stopper steps off the main
platform; save/load mid-hold; the 33 rail regression scenarios byte-identical).

## Leaving a station without turning through its throat (fork feature, no save change)

The route search (`route_t::intern_calc_route`) ignores other trains and lets a train turn round through two
90 degree curves, so a train leaving a stop could plan to run out through the throat behind it and come straight
back in over another platform (Praha hl.n.: Os 5843 south to 2509,2076 and back north over the track at x 2513;
Vysočany: the west throat 2591-2592,1995-1997 into the next platform). It then waited at its exit signal for that
platform for good, and two such trains wanting each other's platforms locked the station (Vysočany 2026-10-22: Os
5841 on y 1994 and Os 9528 on y 1997, Os 9105 behind them). Rail only, never trams; nothing is saved.
- At departure (`convoi_t::avoid_throat_turn`, from `drive_to` before `vorfahren`): a new route that leaves the
  stop and comes back into it within 40 tiles heading the other way is replaced by the way that keeps off the
  stop's other tiles (all but the way out and our own track behind us up to a switch; `rail_vehicle_t::avoid_tiles`
  in `check_next_tile`, `find_route_avoiding` through the waypoints like `calc_route_on`), when there is one at
  most a quarter longer plus 16 tiles. Otherwise the route stays, so layouts whose only way on is that turn work
  as before. A departure from a depot, or with a claim (single-track sections), is left alone.
- Standing at the stop (`convoi_t::reroute_round_taken`, from the CAN_START step when it cannot start, every 2
  calendar minutes; 1/256 month without the calendar): when the first tile ahead held by another train is a tile
  of our stop that our way reaches after leaving the stop (a train in front of us on our own platform is waited
  for as before), it searches the way that keeps off the tiles of the stop other trains hold
  (`rail_vehicle_t::avoid_taken_halt`, `find_route_round_taken`), within the same length limit, and takes it
  through `drive_to` like a departure (it turns round at the platform if the way leads back). Not with a claim, a
  section wait (the single-track rules choose there), or when the holder's line couples with ours.
Measured on the owner's game (close autosave 2026-10-22, from each line's stop tiles): of 7568 departures, 5 rail
ones turn through the throat back into their station; the turn rule changes one (R9 at Kolín, 264 tiles instead of
278), the other four have no other way and keep it. The 39 regression scenarios are byte-identical.

## Mixed traction (fork feature)

A convoy with electric engines and other engines (diesel, steam, ...) needs no catenary
(`convoi_t::needs_electrification()` is true only when all engines are electric). The electric
engines pull only while every one of them is on a tile with catenary; otherwise only the other
engines pull. Under wires the other engines pull too only when that gives a higher top speed with
the current load (`traction_both_under_wire`, chosen in `recalc_traction(true)` from
`calc_speedbonus_kmh`, i.e. at start and at every departure). An idle engine adds no power, no
running cost, no top speed limit, no smoke (`vehicle_t::idle`) and no start sound
(`play_start_sound`); its fixed cost stays. `convoi_t::recalc_traction` sets `sum_gear_and_power`,
`min_top_speed`, `sum_running_costs`, `is_electric` and (road convoys) the overtaking speed
`max_power_speed` for the current mode; `vehicle_t::hop` calls
it when an electric engine of a mixed convoy enters or leaves catenary (`on_wire`). The bonus speed
assumes the better choice under wires; `add_running_cost` credits each tile with the speed the
pulling engines reach with the departure load (`traction_power_speed_*`), so slow unwired sections
lower the average. Minimum speed signs are checked per tile with `get_traction_top_speed(electrified)`.
Nothing is saved: the mode is rebuilt on load. The depot offers electric vehicles in a depot without
catenary once the convoy has another engine and shows the off-wire power and speed; the convoy
details show installed and pulling power and the mode and mark idle engines; the JSON export has `traction` per convoy and
`idle` per vehicle. Convoys with only one kind of engine behave as stock.

## Coupling trains (fork feature, savegame 122.6)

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
  (`couple`, needs those tiles free of other trains and long enough); otherwise they keep waiting.
  Not realistic, but it keeps a missed platform from breaking the pair.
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
Parting in place tested headless (pak128.cs) on a small rebuild of the R18 layout: two pairs on a
60-minute timetable, the primary turning back at the parting stop after waiting for the returning
branch train, the rear part changing places to leave on time; the reverse order (primary goes on);
save/load while parted; the 33 rail regression scenarios unchanged except the parting events.

## Platform signals and station boundaries (fork feature, savegame 122.7)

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

## Autoblock signals (fork feature, no save change)

Signal flag `AUTOBLOCK` (makeobj `is_autoblock=1` with `is_signal=1`, 8 or 16 images like a plain
signal, or 12/24 with yellow: red, green, yellow N,S,W,E, then the same for catenary); the owner's `VZ-Signals-D1-{New,Old,Dwarf}-Block` become autoblocks (new plain
`-Main` objects take their old art). Display only: it drives, reserves and makes the track one-way
exactly like a stock signal (`is_simple_signal` stays true), since trains stop when `block_reserver`
fails, never on a signal's state; the tool places it one-way only (like `P`). Aspect
(`signal_t::refresh_autoblock`, obj/signal.cc): red while a tile of its block, from the signal in
the direction it applies to up to and including the next signal or station boundary that applies
(every switch branch except legs against a one-way signal, at most 256 tiles), is reserved by
another train than the one holding the signal's own tile (so a train standing in a siding of the
block keeps it red until one passes), and red once the head of that train is past it
(`head_is_past`: it holds the tile, which is not on its route from the head to its reservation end);
before that it is never red for others once that train has reserved on into the block. Otherwise
(`get_block_aspect`) yellow when the signal or `LT` at the end of the block is red (its state, any
kind of signal; a plain signal is red until a train reserves past it, an `LT` without aspect images
always) or the block ends at a buffer stop, green when it is not red (green or yellow); at a switch
every branch counts, except that the way the train holding the signal reserved is followed alone
(tiles reserved by it), so it sees its own next signal. An object without yellow images shows green
instead. `get_autoblock_aspect` computes it, `refresh_autoblock` sets it. The train passing it sees
the same (`is_signal_clear` and the `signs` loop of `block_reserver` call `refresh_autoblock` instead
of setting green). Event-driven, nothing per step: any rail signal or `LT` turning red or no longer
red walks back to the autoblocks whose block ends there (`roadsign_t::set_state` calls
`refresh_autoblocks_ending_here`; green to yellow is not passed on, and an autoblock is red only by
its own block, so it goes back one signal); the head of a train entering the tile after an
autoblock refreshes it (`rail_vehicle_t::enter_tile`, `refresh_autoblock( false )`: the ones behind
are red anyway, the train still holds that tile); the last vehicle leaving an autoblock refreshes it
and leaving any signal or `LT` walks back to the autoblocks whose block ends there unless its aspect
change just did (`refresh_autoblocks_behind`, `rail_vehicle_t::leave_tile`); `block_reserver` sets
the signals and `LT`s whose reservation it frees once the whole way is freed
(`refresh_freed_signals`: autoblocks refreshed, others red) and, after reserving over a switch,
refreshes the autoblocks on its other branches; a train entering a depot or deleted
(`refresh_autoblocks_around` from its front and rear tiles); placing, turning or removing any signal
or sign (the autoblocks behind it, `refresh_autoblocks_ending_at` in simtool.cc; the walk back never
passes a one-way signal against its direction and follows each branch up to 256 tiles); after
loading, `refresh_loaded_autoblocks` once the convoys reserved their routes again (`finish_rd` lists
them). `roadsign_t::any_autoblock` (also as `signal_t::any_autoblock`) keeps all of it off until one
exists. Stale until the next train: coupling, a train leaving a depot inside a block, reservations
made by `reserve_route`, building or removing a switch. A stock exe reads them as plain signals.
Tested headless (harness `abstale on` compares every autoblock with `get_autoblock_aspect` each
step): chains, following trains, a branch joining, sidings, depot, deletion, save/load; driving
identical to plain signals, 0 stale aspects in 187000 changes; with 112 autoblocks and 15 trains on
one line about 1% slower than the layout-only rule, plain signals with autoblocks on the map within
noise.

## Standing and overcrowded passengers (fork feature, savegame 122.8)

A passenger vehicle (`vehicle_t::can_carry_crowd`) takes up to its seats (`get_cargo_max`, stock),
then standing passengers up to 2x (`get_standing_max`), then overcrowded ones up to 6.5x
(`get_overcrowded_max`, capped at 65535). `convoi_t::hat_gehalten` loads the seats of all vehicles
first (stock pass), then standing places of all vehicles once no seat of that part of the train
(coupling portion) is free, then overcrowded places once no standing place is free. Overcrowded
places take only waiting packets with `ware_t::missed_connection`: when a passenger train leaves
with no seat and no standing place free, `haltestelle_t::mark_missed_connection` flags every packet
still waiting for its next stops (one pass over the stop's passengers, only at departure of a full
train). The flag takes one bit from `menge` (packet limit now 2^22-1), is part of
`same_destination` (flagged and unflagged packets do not merge), is cleared on boarding and saved
with the packet (122.8). Revenue per hop (`vehicle_t::calc_revenue`) is scaled by the load during
that hop: seats x1, standing x0.75, overcrowded x0.25, shared by everybody aboard. Schedule flags
`no_standing` / `no_overcrowding` (`schedule_t`, saved 122.8, part of the schedule string as
`current|type,flags|`, copied to line convoys) are the two checkboxes on the Loading tab of the
schedule dialog; no standing implies no overcrowding. Unchanged: the full-load minimum means seats, loading
level can go past 100%, line capacity statistics count seats only, the planner ignores it.
JSON export: `no_standing`, `no_overcrowding` per schedule.
UI: the convoy window shows "Seats x/y, standing x/y, overcrowded x/y" (own vehicles only, "no
standing"/"no overcrowding" when the schedule forbids it), the vehicle details give each vehicle's
load as "350/163 passengers (163 standing, 24 overcrowded)" (`vehicle_t::get_crowd_split`), and a
stop's waiting list heads passengers with ", N missed a full vehicle" and marks flagged packets
"(missed)" except in the via-sum sort, which merges them (`freight_list_sorter.cc`).

## Passengers change to the train that leaves first (fork feature, save bit in 122.10)

Passengers and mail who boarded a train standing at a stop (`ware_t::boarded_here`, set in
`vehicle_t::load_cargo` before packets are joined, so they never merge with those riding through;
cleared for every vehicle in `ziel_erreicht` on arrival and on the packet handed to a halt in
`unload_cargo`) move to another train of the same owner that physically starts from that stop first
and takes them to their next stop (`zwischenziel` in its destination list, the stop-type-aware walk
now in `collect_destination_halts`). The departure block of `hat_gehalten` records the stop, both
parts' destination lists and the vehicles at the platform (`leaving_halt`, not saved); the move
happens where the train really starts (`vorfahren` and the CAN_START step, both to DRIVING), so a
train still held by a signal, a passing hold or a train in front never takes anybody.
`convoi_t::take_boarded_passengers` checks each LOADING train at that halt: a packet moves only if the
estimated arrival at its next stop (departure + tiles<<20/top speed + 2 calendar minutes per stop
before it; 1/256 month without the calendar) is no later than with its own train, whose departure
comes from `get_planned_departure`, is now when it is ready, or never when it waits for its load.
Seats first, then standing places if the receiving part allows standing, never overcrowded places;
a coupled train fills each part from its own list. Direct vehicle to vehicle (`take_boarded`,
`add_cargo`): no halt statistics, the free capacity booked at departure is corrected. Nothing moves
back: the receiving train is gone. The bit is saved as bit 1 of the 122.8 `missed_connection` byte
from 122.10 on (no version bump; `ware_t` grew from 12 to 16 bytes). Tested headless with the harness
(`pax` and `loads` commands): local waiting for its slot loses its passengers for X to an express,
keeps those for its own stops and those riding through; express leaving 1 min after a local keeps
them, 15 min after loses them; capacity limit; save/load while waiting; coupled pair filling its
joined part; the 34 rail regression scenarios unchanged.

## Deadlock warning (fork feature, no save change)

`convoi_t::check_deadlocks()` (simconvoi.cc, called after the convoy loop of `karte_t::step`) runs
every 5 calendar minutes (1/64 month without the calendar) and builds a wait-for graph, one edge per
vehicle:
- Rail and tram convoys waiting at a signal or stop (WAITING_FOR_CLEARANCE*, CAN_START*) point at the
  convoy holding the first tile on their route ahead that they have not reserved (up to the second
  signal). Section waits count too (since 2026-10-13), except YIELD, HOLD and the passing holds,
  which time out; ENTRY (at an `LT`, waiting to enter) counts since 2026-10-24 like a plain wait (the
  first foreign tile ahead; a partner still running in is no node). Vršovice: on a track with a `P`
  at its east end only, a westbound passing train's claim ran out of the station (`get_claim_start`
  claimed only past the far throat's last switch), Os 19015 stopped on the unclaimed track and waited
  for the line EC 115 stood on at the `LT`, R 890 behind EC 115's claim: no warning until then.
  Waiting for the single-track line (LINE) points at the holder of
  `section_wait_tile`; waiting for a track at a station (TRACK, LAST_TRACK) at the trains on its
  tracks (`rail_vehicle_t::get_station_occupants`), and a circle through such a train counts only
  when every one of them is stuck too (in a circle or behind one). `check_section_lock` misses locks
  where the line ends at a plain signal (Brno-Chrlice, S2: Os 4727 at the `LT` with no free track,
  the three trains on Chrlice's tracks waiting for the line it stands on; `get_section_after` finds
  no station at the Brno end and calls it a wait), and is never asked at an `LT`.
- Road convoys in those states point at the vehicle that stopped them at their last try:
  `overtaker_t::set_blocked_by` (not saved) is set in `road_vehicle_t::can_enter_tile` and, for city
  cars, in `private_car_t::ist_weg_frei` (`note_blocker`), and cleared when the way is free. The
  stored pointer is only compared with the objects on the stored tile, so a vehicle that left or was
  deleted gives no edge. Standing city cars (speed 0) and waiting convoys found that way become nodes
  too, so a circle of buses and city cars counts; city cars alone are never looked at.
A circle that stays on the same tiles for 30 calendar minutes (1/16 month) posts a `warnings`
message ("Deadlock in Brno: 4 trams wait for each other in a circle and cannot move. 162 more are
stuck behind them.", or "... road vehicles ..."; click jumps there) and lists the circle in the log,
and again every 60 minutes (1/8 month) while it stays, adding "Still stuck after 2h30." (time since
first seen; `warned_at`, kept with the warned tiles so a changing circle keeps its times). A single
message was easy to miss: the owner's message list had it under ~350 "stop too short" messages.
Circles are keyed by their tiles, not vehicles, and a circle touching a tile of one already warned
about is the same jam (buses reaching a stop tile of a jammed ring against the flow replaced the stuck
one there each hour and re-warned). The record lives in memory only (`reset_deadlock_check` on
load), so a loaded save warns again after 30 minutes. Stock warns only per convoy after two months
("is stucked"). Found on 2026-10-03: Brno trams at Hlavni nadrazi locked by plain signals (line 7
standing on the westbound track at the two-way signal 4561,3354 before its crossover, line 9 turning
over the westbound track at 4566), a layout lock the stock game has too. Tested headless: that save
(one warning), a full bus ring with a dwelling stop just before the depot junction (one warning, 16
buses), and a month of the owner's game without a jam (none).

## Reassigning buildings to another town (fork feature, no save change)

A town has no stored boundary: its limits (`lo`/`ur`) are the bounding box of its buildings (+2 when
sparse, `recalc_city_size`), rebuilt on load, and that box is also where it grows (`stadt_t::build`)
and what `find_nearest_city` checks. Which town a building belongs to is saved per building
(`gebaeude_t` city index), so changing the membership changes the limits for good without a format
change. The city window's "Reassign buildings" button (pressed while active) selects
`tool_reassign_city_t` (general tool `TOOL_REASSIGN_CITY`, two-click, `default_param` = the town's
index; no menuconf entry) for the active player: a click on a building of another town (or of none)
moves it, a drag or two clicks moves every such building in the rectangle (a multi-tile building
counts when any tile is inside), town halls stay. Each tile leaves its old town
(`remove_gebaeude_from_stadt`), the first tile joins (`add_gebaeude_to_stadt`), then
`stadt_t::update_targets_after_reassign` refreshes both towns' target lists and theirs in every other
town (centres moved). Population moves as the building weight; `bev`/`arb`/`won` and the history stay.
Display (this client only): while active, every tile of the town has the ground `marked` frame
(`stadt_t::show_buildings_of`, `shown_tiles`, kept up to date in add/remove, rotated in `rotate90`,
dropped in the destructor); while dragging, the buildings that would join get the frame too and a
static tooltip says "To X: N buildings, about M citizens (Y 4, Z 2), town halls stay". The tool's
cursor area is 0 and `karte_t::mark_area`/`station_reach_t::set_marked` keep the frame on the town's
tiles (`stadt_t::keeps_frame`): leaving a stop tile clears the marks of its whole coverage square,
even with the coverage display off. Network games: public service only (button disabled for others).
`remove_city` deselects the tool (indices shift). Tested headless with a throwaway harness (click,
town hall, drag, frames, rotation, 3 months, save/load, city removal) and the window and button
under Xvfb with SDL2; a live drag could not be driven there (no pointer motion while a button is held).

## Landscaping tools (fork feature, no save change)

Six area tools in the slope toolbar (`tool_landscape_t` in simtool.cc, general tool 45, `default_param` is the mode)
next to the stock ones: drag a rectangle of tiles and it becomes level at the first tile's height (`L`; Ctrl+click a
tile first to pick its height for the next drags, Ctrl+click it again to drop it), one level higher (`+`) or lower
(`-`) keeping its shape, an even ramp from the first tile's height to the last one's along the longer side of the drag
with both end tiles flat (`R`), smoothed (`S`, each corner the rounded mean of its 3x3 neighbours; apply again for
more), or gentle (`G`: no slope steeper than one level per tile, halfway between cutting every steeper slope down and
filling it up, so about as much earth is cut as filled; again changes nothing). The land around the area, and the area
towards ways and buildings, slopes at one level per tile (gentle edges, single slopes that ways can use); with Shift
held at the steepest a tile allows (two levels with `double_grounds`, as the stock tools do; less land changes). Ramps
and smoothing keep to one level per tile too unless Shift is held ("Too steep: needs at least N tiles"). The tile
height picked is its lowest corner. While dragging, the area and every tile around it that changes are framed, and a
tooltip gives the height, the edge style, the tiles that change, the price and how many area tiles cannot follow.
Refused in any underground view (stock raise/lower allow sliced views below the slice).
- Planner (`bauer/landscaper.*`, `landscaper_t::plan`/`apply`): a height per grid point for the area plus a margin.
  Tiles that cannot change (`is_plan_height_changeable`: ways, buildings, halts, labels) pin their corners; the area
  gets its wish clamped to what they allow at the slope limit, and the land around follows the area and the pinned
  points only as far as the slopes need (`spread_up`/`spread_down`, two-pass chessboard envelopes). Gentle: the same
  envelopes at one level per tile, nested inside the steep ones (clamp to gentle, then to steep), so the result is
  always a valid surface and gentle wherever the pinned points allow. Every changed tile is then checked as the stock
  tools would (`terraformer_t::can_raise_all`/`can_lower_all` for one node: bridges over it, tunnels under it,
  scenario rules), and the corner span; a tile that fails is pinned and the plan runs again (at most 64 rounds). The
  region's border is not pinned: while the plan changes it, the margin doubles (up to 128 tiles); only then is the
  border pinned, which stops the change short there. Next to a slope already at the limit the change never dies out
  (a stock-made cliff), so a fixed margin left the area short of its level with no obstacle in sight. Never lower a
  point below the sea or a lake next to it, nor a tile whose lowest corner would end below a neighbouring tile's water:
  stock `lower_to` then drains that water and raises its sea floor (found in testing). Raising into the sea makes land
  as the stock raise tool does.
- Apply: one raise terraformer for the tiles with a rising corner, then one lower terraformer, both checked first
  (`max(old, new)` is a valid surface in between). Cost: stock `cst_alter_land` per grid point and level, counted from
  each tile's corners as `raise_to`/`lower_to` count them (shore tiles from the water, not the grid), so preview and
  booked cost agree. Areas up to 128 x 128 tiles. Network: the picked level travels in `rdwr_custom_data`, Shift in the
  tool flags.
- Toolbar: `tool_t::add_landscape_tools` (end of `read_menu`) appends the six, after a separator, to the toolbar that
  holds the raise land tool, unless menuconf.tab places general tool 45 itself. Each needs its icon, a menu skin
  `ForkLandLevel`, `-Raise`, `-Lower`, `-Ramp`, `-Smooth`, `-Gentle` (`tools/fork-landscape`, `steam-fork.sh landscape`
  builds `fork-landscape-icons.pak` into the pakset folder); without it that tool stays out of the toolbar.
Tested headless on pak128.cs with a throwaway hook (a 64x64 world with a hill, a plateau, a two-level cliff and a sea
strip): levelling a hill, raising twice over a road (the road stays, the area tapers to it), levelling next to labels,
ramps along x up and along y down, a too steep ramp, smoothing, levelling into the sea and lowering a coast three
times, the tool's two clicks and the Ctrl+click pick, levelling 4 down next to the cliff (short of the level with a
fixed margin, level now), levelling up with gentle edges (no double slope around), gentle slopes over steep banks (32
double slopes to 0, again: no change); after each the whole map checked (corners match the ground, span within the
limit), no point changed outside the planned tiles, cost booked = cost planned. Level and ramp also through the GDI
window (icons, framed preview, tooltip, applied with the previewed cost). Not tested: a bridge over or a tunnel under
the area, Ctrl and Shift through real input (the window helper cannot fake `GetKeyState`).

## Convoy names (fork feature, no save change)

A convoy's name gets its id in front ("(4486) R12") only while another convoy of the same owner has
the same name (`convoi_t::refresh_name_ids`, called by `set_name` for the old and the new name and by
the destructor; `refresh_all_name_ids` once in `karte_t::load`). `name_and_id` holds the shown name,
`get_internal_name()` the name without the id, which is what is saved, as in stock. A leading
"(number) " is never part of a name (`skip_shown_ids` on rename and on load), which also cleans
names that kept another convoy's id from pasting a shown name. Stock exes show the id always.

## Bus layover (fork feature, savegame 122.12)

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
  next tile. 30 calendar minutes there: one warning. Convoy window "Waiting for a free layover bay at X".
  On a one-side or both-sides tile along a main road the queued bus waits in that road's lane, so more
  buses than bays there hold up the traffic behind them; a cluster on a side road keeps them off it.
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
  ends, single tiles: `has_bay_run_for_us`, owners ignored; with waypoints pending, the scheduled tile must be a
  row's end) leaves it in the lane as before, never queued for good.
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

## Stand bays (fork feature, no save change)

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
  not get across). A bus leaving a stand bay for a Hold (a set-down stand, then a waiting bay) queues for a waiting bay
  as it pulls out (`leave_bay`; `plan_layover` books nothing while a bus stands in a bay), so the gate gives it a free
  one: before, it held in the lane of its scheduled tile and the bus in that tile's waiting bay could not pull out past
  it (19 minutes at the Pelhřimov pulse; scenario `standbays_setdown`). Choose signs never use them (`is_reservable` refuses layover tiles), drawing, parking, pulling out
  and saving are the layover's (`layover_phase`, `layover_pos`, `layover_bay`, saved since 122.12).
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

## Departure board (fork feature, savegames 122.13 and 122.14)

The stop window's departure tab (`gui/departure_board.*`, `gui_departure_board_view_t`) has a board per
kind: passenger trains (rail, monorail, maglev, narrow gauge; metro too), other passenger vehicles (bus,
tram, ship, air) and freight (the stock board, `gui_departure_board_t` in `halt_info.cc`, now freight
only). A line or convoy counts as passenger when its goods categories include passengers (mail only is
freight). Tabs show only when the stop serves more than one kind (`gui_tab_bar_t`, a tab panel without
a body); `scrolly_departure` still wraps the passenger board, so `halt_info_t::rdwr` is unchanged.
- Names (`board_names_t`, checked against every name of the owner's game): line number = the `[XX]`
  in the header of the line name (`R14B !! [R14] ...`, `[C] Praha,...`; markers `!`, `!!`, `<SK>`,
  `{EC}` skipped, a `[SK]` after the route is not the header), else a licence number's last three
  digits (`100167` -> 167, `600008N` -> 8), else a category with a one or two digit number
  (`Ex1/1` -> Ex1, `R08` -> R8; `Os041/1` is a timetable table, no number). Category = the letters
  of that code (Os, Sp, R), shown for a slot whose train is not known. Train number = the start of
  the convoy name (`R 802 "Moravan": ...` -> R 802 Moravan, `Os 3002/3`), else the convoy id (metro
  and `S3 Tišnov - ...` show ids). Stop names are split at ` / `; trains take the part with `<tracks>`
  (else the first without a comma), others the first `Town, Stop` part; `[lines]`, `[district]`,
  `<tracks>` and `(Ex1,R18)` are dropped (`(Gródek)`, `(smyčka)` stay); the town is dropped when it is
  the board stop's town.
- Departures: one stream per schedule entry at the stop that loads, not followed by another entry of
  the same stop (arrival track, then departure track: the last one counts) and with a destination.
  Destination: the next Terminal or All off entry; an All off stop reached from a stop T that leads
  back to T, loading there again (`loads_at_stop_from`), is a siding (destination T; T = this stop right
  away: a run to the siding, no row). Back to T without loading (R23: Ústí západ, Ústí hl.n. All off,
  Ústí západ All off to turn, Ústí hl.n.) it is the terminus.
  Without such entries (buses mostly): the last stop before the schedule comes back to a stop with
  the same board name. Vias: up to 3 (others 2) stops on the way served by the most lines of the kind.
- Rows: a timetabled entry lists every slot (`simline_t::get_first/next_departure_slot`) not used yet
  (`get_last_departure_slot`; fresh-line marks only future slots). Known trains take them in order:
  held at the platform after loading here (delay = its departure delay), loading here
  (`get_planned_departure`), then those coming by arrival estimate (`ticks_until_arrival`, the stock
  guess, plus a minute per lead-in entry: entries before it nobody boards at, waypoints, this stop's
  other entries; a train loading at a timetabled siding is ready after its own slot there). A slot no
  train takes shows the line only and, once it began, a growing delay until its window closes, then it
  goes. Lines without any timetable and convoys without a line show only trains loading or held there and those
  on their way. The first departure of every stream sets the board's time span; each line (or convoy
  without a line) shows up to 5 rows within it. A long span (a line every two hours) lets frequent
  lines fill their five rows.
- Stops without a timetable of a line with one elsewhere are timed from the last entry with a timetable
  before them (the anchor, `simline_t::get_timetable_anchor`): its slots plus the running time from there
  (`add_timed_rows`). Running time = learned (`simline_t::learn_run_time`/`get_run_time`, `run_times`: per
  entry, minutes from being ready to leave the anchor to being ready to leave the stop, averaged a quarter
  per sample, a sample capped at twice the average + 10 min) from the trains' `convoi_t::anchor_entry`,
  `anchor_slot`, `anchor_ready` (set where a train books its slot; the sample is taken where it is ready to
  leave a stop without a timetable); until then estimated (`estimate_run_times`: the distance over the
  tiles + 25% at three quarters of the average top speed of the line's trains, a minute per stop, going on
  from the last learned stop). Rows: the anchor's slots nobody booked yet, moved by the running time, line
  only; trains that booked their slot at the anchor and have not left here yet: their slot + running time,
  expected from where they are (arrival at the next stop + 1 minute + the running time left, or its loading),
  delay the difference (an early train shows on time). Saved (122.13): `run_times` with the line, the anchor
  fields with the convoy; a line's schedule edit clears its times (`set_schedule`), a convoy's schedule
  change its anchor.
- Coupled pairs leaving together (`is_coupled`, not parting here per `get_uncouple_halt`) and slots of
  lines linked by "Couple with" at the same minute with the same next stop are one row that shows each
  train for 3 s in turn ("1/2", "2/2").
- Destination sign (`convoy_sign_t`, cached a game minute per convoy): line badge and where the convoy's trip
  goes (the board's rules, from the stop it boards at or last boarded at; "Not in service" on a run to a
  siding, and from leaving an All off stop until it loads again, e.g. R56 Brno hl.n. All off, then the siding
  odstavné nádraží Jih All off, then Brno hl.n. Regular). The convoy window shows it in one line under the vehicle picture, as wide as the picture
  (`gui_convoy_sign_t`); with "line name mouseover tooltips" the vehicle under the mouse shows the sign in a
  frame (`draw_row`: train number for trains, line badge, destination; no time or delay, the window and the state
  labels have those) with any state text below, instead of "line - convoy name".
- Board texts (savegame 122.14, `schedule_entry_t::board_text`, `board_auto`): a stop of a schedule may set the
  line number and the destination shown for departures from it on, until a later stop sets its own (going round
  the schedule, `schedule_t::get_board_text`); Auto at a stop goes back to the board's own from there. Train
  numbers stay automatic (one line schedule serves many trains). Schedule dialog tab Board: the inputs show what
  applies there (greyed unless set at this stop; the label says set here / from stop N / automatic / automatic
  from here / none from here); Enter sets it, empty or the value shown anyway clears it, Auto toggles, None (line
  number only, a bit in `board_auto`, no save change: `get_board_text` gives "") shows no line number from there,
  empty Enter keeps it. The entry list shows `{line S22, to Brno hl.n.}` / `{no line number}`. They are part of the schedule string (escaped `%2C`, `%7C`, `%25`; an empty last
  field counts) and of `operator==`, not of `same_except_board` (a text edit resets no delay, anchor or learned
  running time). Used by the boards (`fill_stream_texts`), the sign and the hover sign (`convoy_sign_t`).
- Drawn by hand: a blue train board (time, train, line badge, destination with vias below, delay) and a
  dark amber board for the others (coloured line badge, destination and vias, "5 min" up to an hour,
  delay; listed by when they leave, the train board by the timetable). Rebuilt once a calendar minute (or when lines or convoys come or go); clicking a row opens
  its train. Without the calendar times are `tick_to_string` and nothing is timetabled.
Tested on a copy of the owner's game (Brno hl.n., Praha hl.n., Staré Město, Ostrava-Svinov, Zábřeh,
Brno Mendlovo nám.) with a throwaway hook that opens the windows and dumps the rows.

## Station far reach (fork feature, savegame 122.15)

Plan and measurements: `documentation/fork-station-reach-plan.md`. `station_far_reach` (simuconf.tab, saved
with the game, Routing tab next to `station_coverage`, 0 = off; it does nothing unless it is above the Reach):
a house, attraction or factory (workers and mail) that no stop serves within the Reach is served by its
nearest stop with a tile within that many tiles (a square, like the Reach), nearest by straight-line distance
to the stop's nearest tile, exact ties all serve. Passengers and mail only; goods keep the stock Reach. A stop
counts only for the classes a registered line or lineless convoy carries there (`haltestelle_t::reach_served`,
set at the end of `rebuild_connections`), and a stop in the Reach without such a line does not keep the house
from its far stop. Within the Reach nothing changes (all stops serve, parking tiles included), so the owner's
`parking_(catchemnt_area_ext)*` road stops keep working and act as manual overrides; `-strip-parking` (see "Save
export and web viewer") removes the ones the far reach makes unnecessary. A `station_far_reach` set in a simuconf.tab also wins over the value
saved with a game when it is loaded (`env_t::station_far_reach_override`, not in network games), so it can be
changed for an existing game by editing simuconf.tab and loading the save again. The owner's game: Reach 2,
far reach 13 (8 at first; 13 reaches every house of Vratimov, the first town built without parking).
- Data: far entries at the end of `planquadrat_t::halt_list`, on customer tiles only (city buildings,
  attractions, a factory's `pos` tile measured from the bounding box of its tiles, `get_factory_box`: `pos`
  is no corner after rotating); `far_count`, 3 class bits per entry in `far_classes` and `potential_count`
  sit in the padding of `planquadrat_t` (a `static_assert` keeps it 24 bytes). The last `potential_count`
  entries are display only: the nearest passenger stop as if every stop had a line, where no passenger stop
  is in the Reach. `get_haltlist_count()` leaves them out, so stock code never sees them. Gameplay asks
  `is_serving( i, catg )` (stock entry: the halt handles it; far entry: its class) and
  `is_connected( halt, catg )`: start halts (`simcity.cc`), end halts of `search_route` and
  `search_route_resumable`, arrival in `liefere_an`/`reroute_goods`, goods from factories (`verteile_waren`
  skips far entries). `add_to_haltlist`/`sort_haltlist` keep the far entries last.
- Updates (`dataobj/station_reach.cc`): `update_tile` (ring search up to the far reach), `update_area` around a
  stop tile added or removed (`add_grund`/`rem_grund`, plus the `pos` tile of every factory within reach),
  `update_halt` when a stop's handled cargo (`recalc_station_type`, `add_grund`) or served classes change,
  `halt_removed` from the halt destructor (no handle of a deleted stop stays behind), `clear_tile` when a house,
  attraction or factory goes, `update_tile` when one is built. Nothing runs between `suspend()` and `resume()`:
  the whole of `karte_t::load` (lines register their stops only in the players' `finish_rd`, then the reconnect
  loop sets the served classes; the outermost `resume()` runs `update_all`, 343 ms on the owner's map) and
  `enlarge_map`. `rotate90` runs `update_all( true )`. Not saved: rebuilt on every load.
- Display with station coverage shown: stops in the Reach as stock (tint, or filled boxes), far stops as a box
  with a dark border and light centre right of the Reach boxes, potential far stops (no line yet) as only the
  dark corners of that box, in the owner's colour. Hovering a stop marks its Reach squares and the houses it
  serves or would serve through the far reach (`mark_unmark_coverage` -> `station_reach_t::mark_halt`). The
  build-stop cursor of a passenger stop (`tool_t::cursor_far_preview`, `zeiger_t::set_far_preview`) marks beyond
  its Reach square the houses for which it would become the nearest stop (`mark_preview`). Minimap
  passenger/mail coverage, the attraction list and "in network" statistics count far stops; the factory's
  "Connected stops" marks them "(nearest stop)".
- JSON export: `station_far_reach` in the settings.
Tested headless on a copy of the owner's game with a throwaway hook (`reach_test.cc`, not committed; results in the plan, section 8)
that recomputes every customer tile by brute force after each step: load, a 60-minute run, a stop losing and
regaining its lines, removing a stop, building one by an unreached house, hover and build-preview marks,
rotation, save and load; and the three displays in the GDI window. 120 game minutes: +5.3% transported
passengers, -6.9% no route.

## Passenger factor and locality (fork feature, savegame 122.16)

Two simuconf.tab keys set how many passengers the towns send out and how far they go, also for a saved game: set in
a simuconf.tab, each replaces the value saved with a game when that game is loaded (not in network games, as
`station_far_reach`), and the next save keeps it, so the line can go once the game was saved.
- `locality_factor = N` (no index): one factor for every year instead of the `locality_factor[i]=year,factor` table
  (`settings_t::set_locality_factor`: a single entry with year 0, the stock table and save format, so a stock exe reads
  it too). Stock takes the factor in use (`koord::locality_factor`) from the table at load and every New Year, so the
  table is what must change: harness runs that set only `koord::locality_factor` went back to the table at New Year.
- `passenger_factor_override = 1.5`: the passenger factor in steps of 1/16 (`settings_t::passenger_factor_16`, saved
  122.16). Its own key, since every simuconf.tab already sets `passenger_factor = 16`. `passenger_factor` is it rounded
  (at least 1) for stock code, stock saves (`-saveversion 0.122.0` writes 2 for 1.5) and the settings dialog, which
  keeps a fraction unless its number is changed. It is a rate: `stadt_t::step` runs `step_passagiere` every
  (1 << 25) / (buildings * f16 + 16) ticks, stock's formula for whole numbers; `gebaeude_t::get_passagier_level` and
  `get_mail_level` scale by f16 / 256. Export `passenger_factor_exact`.
The owner's game was started with factor 1 and locality 2500 (the table's value from 2050). Measured on a copy of it
with the harness (game hours 6-12 and 12-20 against the unchanged save; page "Passenger Mix Options",
https://claude.ai/artifact/XW9rwNERYTzstqtKGf48pJ): locality alone gave city transport at most
+12% (it moves riders off the trains); factor 2 with locality 1 gave city transport +79%, trains +36%, unhappy x2.1; factor 1.5 with
locality 1 city transport +39%, trains +2 to +10%, unhappy +38%, steady over 20 game hours. The owner chose 1.5 with
locality 1 (2026-10-25). Two runs with the same settings differ up to 6% in train riders, about 1% elsewhere.
Tested headless on that save: keys set (1.5, locality 1), saved and loaded without them (kept), an older save (1, the
2500 table), the stock-format copy (2).

## Stop names stay on their first tile (fork feature, savegame 122.17)

The name of a stop is drawn on the tile that holds it (`tiles.front()`, the ground's text). Stock moves it to the tile
nearest the level-weighted centre of the stop (`haltestelle_t::recalc_basis_pos`) after every extension, upgrade, merge
and removal of a tile. `station_name_on_first_tile` (settings_t, saved with the game; checkbox in Settings > General, key
`i` in the owner's menuconf, next to `numbered_stations`; also simuconf.tab, which then wins over the saved value at load
like `station_far_reach`) makes `recalc_basis_pos` do nothing: a new stop has its name on its first tile and keeps it
there; when that tile is removed, `rem_grund` (stock) gives it to the oldest tile left. Switching it runs no code, so no
name moves; only the next change of a stop follows the rule in force. Names stock already centred stay where they are
(the first tile is not recorded). Export `station_name_on_first_tile` in the settings.
Tested headless on pak128.cs with a throwaway hook (grow, upgrade, remove the name tile, merge, both modes; switching
both ways moved no name; save/load, the simuconf override, a 0.122.16 copy) and the checkbox in the GDI window.

Moving a name by hand (no save change): the stop window's "Move name" button (next to the name field, pressed while
active) selects `tool_move_halt_name_t` (general tool `TOOL_MOVE_HALT_NAME`, `default_param` = the stop's id, no
menuconf entry); a click on a tile of that stop (the clicked level, else the stop's tile on another level of that square)
puts the name there, then the query tool comes back. Refused: a tile of no or another stop, a tile with a marker (its
text). `haltestelle_t::move_name_to` does the move for the tool and for `recalc_basis_pos`: it keeps the tile's road
reservation (stock dropped it when re-centring) and refreshes the open stop window's title, which pointed to the old
tile's freed text (stock showed garbage there after an extension). Same rights as renaming: anyone in a single player
game, the owner in network games. With `station_name_on_first_tile` the moved name stays; without it the next change
of the stop centres it again.

## Platforms (fork feature, savegame 122.18)

Plan and design: `documentation/fork-platforms-plan.md`; mockups on the owner's Hranice na Moravě:
https://claude.ai/artifact/8tUv6ZQECFpcEDw28TJi7i (`tools/mockups`). Replaces the ~14,200 hand-written markers that
list lines at stops. All four phases of the plan are in (cards, numbers, boards, display and sign objects).
- Model (`simplatform.*`): a platform is a station track (a row of the stop's tiles on one track,
  `stop_waytype` from the building) or a stand (one road or tram stop tile in one travel direction: a through tile has
  two, a dead end one; per tile because the owner numbers the tiles of a bus station row separately); ships and
  aircraft get one per tile, no card. No stand (`is_no_stand`): a layover tile, and a goods-only building
  (pak128.cs `Zasobovani`, `CarStop`) or `parking_(catchemnt_area_ext)*` tile where no passenger or mail line stops
  (the owner has bus stands on goods buildings, e.g. underground UAN Florenc); stop poles that enable nothing
  themselves stay stands. A number on such a tile stays with the tile and moves to no other platform. On the
  owner's save (2026-11-22) that left out 8,615 of 66,448 platforms, 239 of them layover tiles with All off arrivals. `platforms_t::build` works them out with the lines that board there (passenger
  lines with convoys; a loading entry, with the next stop after any further stands or tracks of the same stop: a bus boarding on two bays of one stop shows at both, an All off arrival stand only as arrival), grouped by the next stop where
  passengers may get off, with the departure board's line number and destination
  (`gui_departure_board_view_t::get_departure_texts`), arrivals ("arr.": lines that only let people off there, and since
  2026-11-29 every line whose trip ends there, also where it boards again: `trip_ends_at`, the departure from the stop
  before goes to this stop as the boards reckon destinations; tram 19 at Praha, Pankrác; 1,759 of 50,866 platforms on
  the owner's save gained arrivals, termini mostly; a card shows them only when a cell is left), rule 4 (a group
  names its next stop only when the platform has several groups or a line of it leaves another platform for another
  stop), order by letters then number. Cached per stop (`haltestelle_t::get_platforms`, `platform_stamp` bumped in
  `rebuild_connections`, `add_grund`/`rem_grund` and on numbers; `platforms_t::epoch` on stop and line renames, schedule
  changes and a line's first or last convoy). Never per frame unless something changed.
- Directions: `simline_t::entry_ways` (saved 122.18, kept for entries whose neighbours stayed across a schedule edit):
  per entry the travel direction on arrival (`ziel_erreicht`, the front vehicle) and the first step of the way out
  (`convoi_t::learn_departure_way` when it starts driving from that stop). Until a vehicle was seen, a guess from where
  it comes from and goes to. The arrival picks the stand of a through tile; the departure is the arrow.
- Numbers: `haltestelle_t::platform_labels` (anchor tile, stand direction, text up to 7 characters, saved 122.18 with
  `platform_flags`). A label belongs to the platform with its tile (a removed tile: the platform next to it; two on
  one platform: the older wins); tracks without one get the next free number across the station, highest level first
  (a metro under a station after it), and keep it. Stands get none until typed. Numbers change only in
  `platforms_t::update_labels` (after loading in `haltestelle_t::finish_rd`, at the next world step for stops whose
  tiles changed, `labels_changed` from `add_grund`/`rem_grund`, and from the tool): `build`, which the display calls,
  only reads them, so clients that look at different stops stay alike. `rotate90` turns anchors, stand directions and
  `entry_ways`. `SIM_SERVER_MINOR` is `SIM_SAVE_MINOR`: network resyncs saved at 0.122.0 and lost every fork field. Typed through the simple tool
  `TOOL_CHANGE_PLATFORMS` (`f,HALT,FLAGS`, `n,HALT,X,Y,Z,DIR,TEXT`, `a,HALT` renumber tracks, `s,HALT,LETTERS,EMPTY,ALL`
  stand numbers), so network safe.
- Headings (2026-11-22): a group stays the lines with one next stop, but its cards name the nearest stop ahead that every
  line of the group reaches on its trip (a Terminal or All off entry ends it; 6 stops ahead of a stand, 4 of a track)
  and that is clearly more important than the next stop: at least twice its weight and two more (`find_heading` in
  `simplatform.cc`). Weight: passenger lines with vehicles at the stop, each line number once (`board_names_t::
  get_line_number`); for a stand train and metro lines count fully, for a track buses and trams a quarter. A heading
  another group of the platform also has or goes to next falls back to the next stop. Compact cards show the heading, the
  table, the tab and the platform window "Rajská zahrada via Ronešova" (`platforms_t::get_group_name`); export
  `heading_halt_id`, `heading_name`. Tuned with a prototype on the owner's save: 11,013 of 31,317 groups get one
  (Poliklinika Černý Most -> Rajská zahrada, Bučovice -> Brno hl.n.); a metro at a main station keeps its next stop.
- Cards (`gui/platform_cards.*`, drawn by `main_view_t::display` after the overlays): number box, then per group the
  chips (train navy, bus blue, tram red, six to a row, "+N" after three rows, four cells at most), the arrow and the
  next stop. Tracks default to the table (a row per next stop, every line with where it ends), `PLATFORMS_TRACKS_COMPACT`
  the compact form; stands default to next stop, `PLATFORMS_STANDS_DEST` adds destinations. A tab on top of each card
  names its stop (normal zoom and closer, the board's short name for the card's kind: `Praha-Vršovice` on a track, `Praha,
  Nádraží Vršovice` on a stand; owner's request 2026-11-29: cards of neighbouring stops mix). Stops and cards are
  checked against the view in 32 bits first (`near_view`): `viewport_t::get_screen_coord` gives 16 bits, so on the
  owner's map the cards of far stops (Ostrava at Dobříš) wrapped onto the screen with all stops shown. A track's card at its end
  further left on the screen, a stand's beside its kerb right of the travel direction with a leader. Cards and name
  tags of all shown stops avoid each other. One zoom step out chips and arrows only, further out none. View
  `env_t::platform_cards` (simuconf `platform_cards`, not saved; key N unless menuconf binds `TOOL_PLATFORM_CARDS` or N;
  Display settings > Stations): off, chosen stops (`PLATFORMS_CHOSEN`, default), all stops; the stop under the mouse and
  stops with an open window always. The card under the mouse draws in full (and stays the hovered one while the mouse is on it or where it was
  small: drawn in full elsewhere it blinked every frame; harness `hoverscan`); with the query tool a click opens the
  platform window, Shift+click switches the stop's form for that kind (`siminteraction.cc`).
- Windows (`gui/platform_info.*`): the stop window's Platforms tab (number inputs, where: kind, travel arrow and
  direction, tile as a link that centres the map, lines by next stop; rows in the walk order; pointing at a row marks its
  tiles, the plate or card under the mouse lights its row; "Number plates on the map" (on while the tab opens; ticking map labels or a card form turns it off so the cards show, any numbering control back on), map labels, "Track/Stand cards with destinations", number tracks across,
  "Number on map" = `TOOL_NUMBER_PLATFORM`, "Unused stands", "Stands 1, 2, 3" / "A, B, C"); the platform window (the next
  departure with the number and destination at double size, then the full table).
- Numbering (2026-11-22, the owner could not tell stands apart in the tab): while a stop's Platforms tab is shown (it calls
  `platform_cards_t::touch_numbering` every frame), its number editor is open or its number tool is active, that stop
  shows a plate per track and stand instead of the cards (number or a dashed "?", stand arrow, dimmed when no line uses
  it, yellow when marked or under the mouse) and no other stop shows cards. Stands no line uses only with "Unused stands"
  (`platform_cards_t::show_empty_stands`, this client). A click on a plate (query or number tool) or a platform tile with
  the number tool opens `platform_number_editor_t` by the plate: Enter, Tab or Down keep the number and go to the next
  platform, Shift+Enter or Up back, "Next empty"; it marks its platform, refreshes a number changed elsewhere while
  nothing was typed, and moves the map only when the platform is off the screen. Numbering mode and the marks the tab and
  editor keep are renewed every frame (counted in frames, not time: a 300 ms timer dropped them in the background window). Walk order
  (`platforms_t::get_walk_order`): tracks by number, then stands as you read the map (screen y, then x, of the kerb).
  "Stands 1, 2, 3" / "A, B, C" (`s` command): a click gives only the stands without a number the lowest free ones in
  that order and keeps every number already there (the 1,701 from the markers); Shift+click numbers every stand anew.
- Boards: train board Track column, the other board Stand column, only when a row has a number
  (`gui_departure_board_view_t::set_row_platforms`, `platforms_t::get_platforms_of`): planned (the schedule tile's
  platform, via colour), confirmed (standing there; rail: route end reserved by the convoy or a claimed track; road: a
  choose sign sent it to another tile), changed (yellow box blinking every 3 s, planned number crossed out). Convoy
  window departure row ", track 3" / " instead of 7", the destination sign and the hover sign end with the number,
  the schedule editor appends ", track 7".
- Markers: `-platform-markers numbers|strip|both [-platform-keep FILE] [-platform-report FILE]`
  (`dataobj/savegame_platform_markers.*`, with -saveas, else a dry run; `steam-fork.sh platform-markers[-dry]`). Numbers
  from `N3/7:`, `K2:`, `14 -`, `14:`, `J -` within one tile of a stop (the track the marker is on, else the nearest
  platforms in tiers, without those other parts of the marker took, the one whose lines the text names most); stops
  whose stand markers name destinations get `PLATFORMS_STANDS_DEST`. Strip removes a marker whose every line token
  (`Ex1/1,2` = Ex1/1, Ex1/2; `RJ1/1-7`; `<..>` left out) is a chip or the code of a line whose schedule stops there.
  On the owner's save of 2026-11-08: 1,707 numbers (Hranice: tracks 7, 6, 3, 2, 1 and 13 of its 15 stands as on the
  markers), 130 stops with destinations, 15,407 markers removed, 18,802 kept (road signs, names, line variants that
  exist on no line). A marker whose number no nearby platform took stays, whatever its lines.
- Objects (phase 4, `tools/fork-platforms`, README there): road sign flags `PLATFORM_DISPLAY` (bit 13, makeobj
  `is_platformdisplay=1`) and `TRACK_SIGN` (bit 14, `is_tracksign=1`) for track, road and tram; no vehicle reads them
  (every sign check tests other flags). Only on stop tiles; one click places or turns them (one direction, the other,
  both: the kerbs a stand object serves), no dragging (`is_valid_pos` returns 1), Ctrl+click one on every track or
  stand of the stop. The game draws the whole panel or plate and the text (`display_objects` in
  `gui/platform_cards.cc`, overlay pass, normal zoom and closer, every stop on the screen in any card view): a 3x5
  LED font with Czech, Polish and German accents, stepping a pixel down per two along (up on north-south platforms);
  the display a row per platform of its tile (number, time, line, destination or vias in turn every 3 s, the delay
  when late; `get_next_platform_departure`, cached a minute for 64 stops, rebuilt when the stop's platforms change, at most 4 rebuilds per 250 ms), the sign its number and three lines.
  Placeholder art: `steam-fork.sh platforms` builds `fork-platform-objects.pak` into the pakset folder. Seen at
  Hranice (owner's save) and on the test layout with the placeholder pak as an add-on (`-addons`, harness
  `platformsign NAME X Y DIRS [ctrl]`).
- Export: stops `platform_flags`, `platforms`; schedule entries `platform`; convoys `platform`, `platform_state`.
- Tests: `platforms_basic`, `platforms_changed` (harness `platforms`, `expect_platform`, `expect_lines`,
  `expect_platform_state`, `platformnumber`, `cardview`, `platformsign`). Seen on the owner's save through the harness screenshots:
  cards at Hranice (station, bus station, streets), the tab, the platform window, both boards.

## Windows: the fork is the Steam game (since 2026-09-12)

The owner plays the fork through Steam. `tools/windows/steam-fork.sh` (run from Git Bash) builds
with MSYS2 MinGW64 and installs the result as `simutrans.exe` in the Steam game folder
(`D:\SteamLibrary\steamapps\common\Simutrans`); the exe Steam shipped is kept next to it as
`simutrans-stock.exe`, and a Steam update that replaces `simutrans.exe` is detected and backed up
again on the next install. `install` also appends the fork's `simutrans/text/en.tab` pairs that
Steam's `text/en.tab` lacks (Steam's file kept as `en.tab-stock`) and copies the help pages the
fork changed (`text/en/*`, originals as `*-stock`); `restore` puts both back. Commands: `build`, `install`, `update` (both), `restore` (stock exe
back), `status`, `downgrade NAME [OUT.sve]`, `export NAME OUT.json`.

**Every install goes to this PC and to OneDrive, so the owner's other PCs never fall behind.**
- After every fork change that is merged to `main`, run `tools/windows/steam-fork.sh update`. Its `install`
  puts the exe and texts into the local Steam folder *and* into `D:\OneDrive\Games\Simutrans`
  (`ONEDRIVE_GAME_DIR`), the folder the other PCs install from. Never copy `build/default/sim.exe` into the
  Steam folder by hand: that skips OneDrive, and a save written here then does not load on the other PC.
- `steam-fork.sh status` says whether the OneDrive copy matches the installed exe; fix a mismatch with
  `install`.
- Pakset changes go into `D:\OneDrive\Games\Simutrans\pak128.cs` (the pakset repo's `PAK_TARGET_DIR`).
  Steam's `pak128.cs` here and on every other PC is a junction to that folder, so a pak installed there
  reaches every PC; never install paks into a Steam folder directly.
- The user dir `D:\OneDrive\Documents\Simutrans` (saves, `simuconf.tab`) is the same OneDrive folder on
  every PC (Documents redirected).
- Push `main` before (or right after) `update`: a Mac builds the fork from origin with
  `tools/mac/mac-fork.sh update` (see "Playing on a Mac"), and `install` warns when the installed build
  is not on `origin/main`.
- On the other PCs, `D:\OneDrive\Games\Simutrans\install.ps1` (run by `Games\runas-<pc>.ps1`, on the Yoga
  every 15 minutes by the "Sync Games to OneDrive" task) junctions `pak128.cs` and copies the exe and texts
  into that PC's Steam folder when they changed (Steam's exe kept as `simutrans-stock.exe`). It is not in this
  repo; it skips everything when the OneDrive folder has no exe. The owner's how-to is the Obsidian note
  `D:\Notes\VZ Notes\Simutrans fork on another PC.md`.

The build is `STATIC = 1`, so the exe needs no MinGW DLLs and runs from Steam. `config.default`
for it (the script writes this if the file is missing):

```
BACKEND = gdi
OSTYPE = mingw
DEBUG = 0
OPTIMISE = 1
MULTI_THREAD = 1
USE_FREETYPE = 1
USE_ZSTD = 1
WITH_REVISION = 0
STATIC = 1
FREETYPE_CONFIG = pkg-config freetype2
```

MSYS2 is at `C:\msys64` (`winget install MSYS2.MSYS2`), packages: `make mingw-w64-x86_64-gcc
mingw-w64-x86_64-freetype mingw-w64-x86_64-zstd mingw-w64-x86_64-libpng mingw-w64-x86_64-brotli
mingw-w64-x86_64-bzip2 mingw-w64-x86_64-zlib mingw-w64-x86_64-pkg-config`. `FREETYPE_CONFIG` is
required or `display/font.cc` fails on `ft2build.h`. From Git Bash the build is
`MSYSTEM=MINGW64 /c/msys64/usr/bin/bash.exe -lc 'cd <repo> && make -j20'` (the login shell ignores
the caller's cwd). Visual Studio (`Simutrans.sln`, GDI Release) also works but needs the .lib files.

The user dir is the redirected Documents folder `D:\OneDrive\Documents\Simutrans` (saves in
`save/`, add-ons, `settings.xml`, autosave). Its `simuconf.tab` holds the owner's fork settings:
`minutes_per_month = 480`, `calendar_seasons = 1`, `pak_file_path = pak128.cs/` (no pakset dialog)
and `warn_doubled_objects = 0` (a fork key: the doubled-objects list is only logged). The
`addons/pak128.cs` folder there is empty, so "reading addon object data failed" at start is
expected; the add-ons live inside the pakset folder. The owner's main game is `save/FORK-CZR.sve` (fork
save format 0.122.1); `save/CZR.sve` is the last stock-format save of the same game.

Batch mode: `-load NAME -export FILE.json` dumps a game, `-load NAME -saveas FILE.sve
[-saveversion 0.122.0]` rewrites it and quits. Version 0.122.0 leaves out the fork's fields, so
the stock game (or the stock exe, `steam-fork.sh restore`) can open the file; that is what
`steam-fork.sh downgrade NAME` does (writes `save/NAME-122.0.sve`). Both must run from the Steam
folder with `-use_workdir -objects pak128.cs` so pakset and add-ons are found; the script does
that. Loading the 175 MB save takes about a minute. The pakset reports "doubled objects" and
missing producers for some goods; both are tolerated in batch mode.

Verified on the real save: export (65 MB JSON), the calendar clock, and the fork loading and
saving the game. To test the viewer with the real file, serve `tools/saveviewer/` and the JSON
over http (see `tools/saveviewer/README.md`); Playwright for Python is installed and drives the
installed Chrome (`channel="chrome"`).

Welcome screen build info: `tools/fork-build-info.sh` writes `fork_build_info.h` (ignored) with the
version (`122.0+N (hash)`, commits since the tag), build date and up to 12 commit subjects, which
`gui/banner.cc` shows under the version. `build` passes the commit installed in Steam
(`simutrans-fork.commit`, written by `install` from `build/default/sim.commit`) as `FORK_SINCE`, so
the list is what is new since the installed build (the latest commits when nothing is). The MSYS2
shell has no git, so the script runs from Git Bash before `make`; the Makefile runs it itself only
where git exists (macOS) and defines `FORK_BUILD_INFO` when the header is there.

GUI checks on Windows: `tools/win-test/win.ps1` screenshots the GDI window and sends clicks and
keys (`pwsh tools/win-test/win.ps1 shot out.png`, `click X Y [left|right|middle]`, `keys "{ESC}"`).
Coordinates are client-relative like the macOS helpers.

Saves and autosaves from the fork carry the fork's save version, which a stock exe refuses, so
`downgrade` the saves you need before `restore`. `settings.xml` is written with the stock version
string (`SETTINGS_SAVE_VER_NR`) on purpose: an exe that finds a newer `settings.xml` deletes it,
and the next start then asks for the language (the fork now picks English silently anyway).
