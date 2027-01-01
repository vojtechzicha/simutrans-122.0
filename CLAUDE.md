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
- macOS input (Retina clicks, trackpad scroll and pinch, the touch screen: `sys/mac_gestures.mm`,
  `sys/touch_gestures.*`): `documentation/fork-features/mac-input.md`. Keep `SDL_WINDOW_ALLOW_HIGHDPI`
  commented out in `sys/simsys_s2.cc` (with it every click misses).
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

`tools/mac/mac-fork.sh` (`deps`, `build`, `install`, `update`, `status`, `run`, `uninstall`) builds a release into
`build/mac-release` (own `config.mac-release`) and installs `~/Applications/Simutrans Fork.app`, with `pak128.cs` and
`~/Library/Simutrans` linked to OneDrive, so the Mac plays the same pakset and saves as the Windows PCs. It builds from
origin, so push `main` first. Details (NTFS-like folder sorting for doubled objects, the `temp-load.sve` rules at start):
`documentation/fork-features/mac-play.md`.

## Save tools

Batch modes on a loaded game, each quits when done (headless on macOS: `SDL_VIDEODRIVER=dummy -nosound -nomidi`):
`-export FILE.json` (format in `tools/saveviewer/README.md`, viewer `tools/saveviewer/index.html`; keep the JSON keys
stable, exporter and viewer are one format), `-rename LIST.tsv`, `-strip-parking ...`, `-platform-markers ...`,
`-regions FILE`, `-villages convert|revert`, `-borders PLAN`, `-saveas OUT.sve [-saveversion 0.122.0]` (without `-saveas` the edits are
dry runs; an older version turns village halls back into placeholders), `-forktest SCRIPT`. Details:
`documentation/fork-features/save-tools.md`; Windows wrappers in `tools/windows/steam-fork.sh`.
The running game serves the viewer live at http://localhost:13390/ (`network/live_server.*`, main thread, snapshot built in
slices, live boards and trains, `#board/ID` full-screen board, the stop window's "In browser" button; `simuconf.tab`
`live_viewer_port`, `live_viewer_lan`):
`documentation/fork-features/live-viewer.md`. The viewer is built into the program (`network/live_viewer_files.cc`):
after changing `tools/saveviewer`, run `python3 tools/saveviewer/embed.py` and commit its output.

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

## Fork features

Each feature's full description (behaviour, the functions involved, what is saved, how it was tested and on which
real-game cases) is in `documentation/fork-features/`. **Read the feature's file before changing or explaining that
feature, and update it (not this file) when the behaviour changes**; keep this index line in step. Larger designs:
`documentation/fork-rail-signalling-plan.md`, `fork-platforms-plan.md`, `fork-station-reach-plan.md`, `fork-walking-links-plan.md`.

Savegame versions so far: 122.1 calendar, 122.2/122.4 timetable, 122.3 stop types, 122.5 Hold, 122.6 coupling,
122.7 platform signals, 122.8 crowding, 122.9 departure window, 122.10 block posts and boarded bit, 122.11 delay,
122.12 layover, 122.13/122.14 departure boards, 122.15 far reach, 122.16 passenger factor, 122.17 stop names,
122.18 platforms, 122.19/122.20 regions, 122.21 villages, 122.22 region land as tiles, 122.23 name codes written in, 122.24 through trains and extra services, 122.25 walking links, 122.26 city board. Saves of the fork do not load in the stock 122.0 exe (`steam-fork.sh downgrade`, `-saveversion`).

Timetables and passengers:
- `calendar-timetable.md`: `minutes_per_month` clock (`karte_t::get_calendar_minutes`), stop types (Regular, Terminal,
  All off, Only load/unload, Hold), departure slots (`simline_t::take_departure_slot`), departure window, delay, missed
  slot, own slots (no slot of an earlier trip, hidden intervals at Terminal stops), the schedule dialog tabs.
- `crowding.md`: standing and overcrowded passengers, `missed_connection`, revenue by load.
- `boarded-transfer.md`: passengers move to the train that leaves first (`take_boarded_passengers`).
- `through-trains.md`: change points and passed stops (the planner sees no ride across them; passengers decide when
  boarding to ride on, `find_ride_through`, `ware_t::planned_via`), extra services (planned only at stops nothing else
  serves, `is_extra_only`; elsewhere waiting passengers board when it suits them, `fetch_extra`), `ride_rules_t`, the schedule window's Through tab.
  Plan: `fork-through-trains-plan.md`.
- `departure-board.md`: the stop window's train / other / freight boards, names (`board_names_t`), learned running
  times, board texts per schedule entry (`Ex1/R62`: two line numbers shown in turn), destination signs (`convoy_sign_t`),
  the city board (a rail schedule listed with the buses and trams: the metro; `schedule_t::city_board`).
- `platforms.md`: platform model (`simplatform.*`), numbers, cards on the map, the Platforms tab, boards' track column,
  marker conversion, platform display and track sign objects.
- `station-far-reach.md`: houses with no stop in the Reach use their nearest stop (`dataobj/station_reach.cc`).
- `passenger-factor.md`: `passenger_factor_override`, single `locality_factor`.
- `regions.md`: region tree with land per tile (`dataobj/regions.*`; a town is in its town hall's tile's region,
  moving it moves its ground), seeded once from real okres/kraj borders (`tools/regions/make_regions.py`,
  `-regions FILE`) and edited in the game (Regions window `gui/regions_frame.*`, map tool `gui/region_edit.*`: brush,
  outline, towns, pick; badges in the town window and city list), out-of-town passengers by ring
  (`stadt_t::recalc_rings`, `region_share`, the town window's Destinations tab). Plan: `fork-regions-plan.md`.
- `villages.md`: village halls (`building_desc_t::village_hall`, half the town hall), buildings by nearest hall
  (`gebaeude_t::village`), the placeholder conversion (`dataobj/villages.*`, `-villages convert|revert`), names with
  a code by hand ("Lhota [BN]": hidden on the map, kept in stop names; `stadt_t::get_full_name`); only the core makes a
  town's limits; real borders (obec, POU, ORP; Praha by správní obvod) from `tools/borders/run.sh` and `-borders PLAN`.
- `stop-names.md`: names stay on the first tile, "Move name" tool.
- `walking-links.md`: stops joined on foot (cost 0 = one place, 1-8, automatic within `walk_link_distance`), the exact
  route search, where passengers walk (`board`), Split off; stop window tab Walking. Plan: `fork-walking-links-plan.md`.
- `convoy-names.md`: ids shown only for duplicate names.

Rail:
- `choose-signal-overtaking.md`: detours past standing trains to an end-of-choose sign, stepping aside for a faster
  train, keeping a track for the other direction (`keeps_track_for_other_side`).
- `platform-types-hold.md`: platform types by cargo, the Hold stop, waiting for passing trains in a choose area
  (`get_passing_train`), the Hold marker.
- `platform-signals.md`: `P` platform signals, `LT` station boundaries, claims, single-track sections, last free track,
  bays, block posts, longest waiter first, entry signal aspects, held at the platform, stops in a throat. The biggest rail file.
- `single-track-overtaking.md`: overtaking at `LT`/`P` stations (`holds_for_overtaker`, `get_station_overtaker_ways`).
- `throat-turn.md`: leaving a stop without turning back through its throat (`avoid_throat_turn`).
- `coupling.md`: two lines' trains coupling and parting at a stop, missed couplings, late running.
- `autoblock.md`: autoblock signal aspects; a train let past the last autoblock asks the main signal behind it at once, so it can show green.
- `long-cars.md`: cars longer than a tile (17, 18 carunits since 1 Jan 2027): no jump when leaving a stop or loading, the tile
  a car reaches over stays in the route and reserved (`get_tiles_between`, `reserve_train_tiles`).
- `mixed-traction.md`: electric plus other engines, only the ones that can pull.
- `deadlock-warning.md`: wait-for graph of rail and road vehicles, circle warnings (`check_deadlocks`).

Road:
- `passing-standing-buses.md`: passing a bus standing at a stop, reservations from behind at choose signs.
- `bus-layover.md`: layover tiles and bays, queueing at the gate, long buses over several tiles.
- `stand-bays.md`: loading stands off the lane (`standbay` flag), roles of bays, Pelhřimov layout lessons.
- `double-size-pictures.md`: an image may bring the same picture at double size (`NAME@2x.png` beside the sheet, makeobj adds it as
  child `IM2X`), shown when zoomed in; older programs skip it. Also the closest zoom, 3/1.
- `street-signs.md`: one way, no entry, roundabout signs face the driver who reads them, no entry also on bends (`faces_exit`,
  `calc_street_sign_image`); never more than four pictures (older programs take the sign for a traffic light).
- `roundabouts.md`: buses waiting for each other in a closed circle (a 3x3 rondel with a bus on each corner) move up:
  one goes first onto the free junction (`road_vehicle_t::waits_in_circle`); the Jižní Město lock, layout tests.

Map and tools:
- `crash-rescue.md`: an error (assert, crash) in a running game saves it first to `save/rescue-<pak>-<time>.sve`
  (`arm_rescue` in `simmain.cc`, never loaded at start); a new route that does not start under the train is searched
  again, never laid out (`drive_to`, message and `route-fixes.txt`). Cause (8 Dec 2026): `INT_CHECK` inside a route
  search ran `sync_step`, whose searches overwrote the shared nodes; `interrupt_check` now waits while
  `route_t::is_searching()`.
- `reassign-city.md`: moving buildings to another town.
- `jump-to-position.md`: a click on the status bar's coordinates opens Jump to, which takes "1234, 567" as pasted.
- `landscaping.md`: level, raise, lower, ramp, smooth, gentle area tools (`bauer/landscaper.*`).
- `build-window.md`: the Build window (`gui/build_catalog.*`, `build_picture.*`, `build_window.*`): the toolbars' tools as
  picture cards with version switches, signal table, search, pick from the map (`q`), quick bar; card files from the pakset's
  folder `build`; `build_window = 0` for the old toolbars.

## Windows: the fork is the Steam game

The owner plays the fork through Steam on Windows. `tools/windows/steam-fork.sh` (Git Bash, MSYS2 MinGW64, static GDI
build) `update` builds and installs it into the Steam folder and into `D:\OneDrive\Games\Simutrans`, from which the
other PCs install; never copy `sim.exe` into the Steam folder by hand. Push `main` before or right after. The user dir
(saves, the owner's `simuconf.tab` with `minutes_per_month = 480`) is OneDrive's `Documents/Simutrans` on every PC. Build
setup, `config.default`, batch mode, downgrade and the GUI helpers (`tools/win-test/win.ps1`): `documentation/fork-windows.md`.
