# Save viewer

A page that reads the JSON a Simutrans save exports and shows the network: a dashboard, diagnostics, line timetables
and graphic timetables, departure boards, station track layouts with signals, spider maps, and a map with the real
track and the trains on it. No build step, no libraries, no network access: `index.html` with `viewer.css` and the
plain scripts in `js/`, which work from `file://` as well as over http. Open it and drop the JSON on it.

## Exporting a save

```
simutrans -load CZR -export czr.json
```

The game loads the save, writes `czr.json` and exits. The file holds the map metadata, the settings,
the players, lines, stops, convoys, cities, factories and the goods table. All ids are the game's own
ids, so the viewer can link a line to its stops and convoys.

## Opening the viewer

Double-click `index.html`, then drop the JSON on the page or press "Choose file". That works from
`file://` in Chrome and Edge on Windows and macOS.

If you prefer a URL, serve the folder and pass the file name in the query string:

```
python3 -m http.server 8765 --directory tools/saveviewer
```

then open `http://localhost:8765/index.html?file=czr.json` with the JSON copied into this folder.
The page fetches that name on load and falls back to the file picker if it is not there.

## Live, from the running game

The game serves this viewer itself at **http://localhost:13390/** (`documentation/fork-features/live-viewer.md`). It
builds a snapshot while it runs on: the same JSON as `-export`, ready in 15–25 s on a large game, with progress shown.
The clock, the trains on the maps and the stops' departure boards then stay live (every 2 s). **Refresh** in the top bar
takes a new snapshot. `#board/ID` (the "Full-screen board" button on a stop's page; `#board` to choose a stop) shows a
stop's boards large, for a second screen, at once and without a snapshot. The game carries its own copy of these files
(`network/live_viewer_files.cc`): **after changing the viewer, run `python3 tools/saveviewer/embed.py`** (the Makefile
does it when python3 is there) and commit the result.

## What the views show

The top bar has the save, the calendar time and a search box (`/` or Cmd/Ctrl+K) over lines (also by number),
stops, towns, regions and convoys, accents folded. Every page has an address (`#line/17/timetable`, `#stop/5/layout`,
`#map/line/17`, `#map/@2509,2023`), so the back button and links work.

- **Overview**: counts, convoys by what they do now (running, waiting, stuck a month or more, in depot), lines by
  type with last month's carried passengers and profit, the most and least profitable lines with a 12-month
  sparkline, the stops with the most passengers waiting, players.
- **Diagnostics**: everything that looks wrong, ranked critical, serious, warning, note, by kind: convoys stuck a
  month or more (critical on rail), possible deadlocks (rail trains stuck a month or more that each stand next to
  track another of them holds, grouped; the export has no routes, so these are leads), late trains (5 minutes or
  more at their last timetabled stop), missed couplings and coupling points the trains never reach, timetables the
  fleet cannot run (a round trip from the first timetabled stop back to a slot there against the trains of the
  line), timetabled stops whose slots do not match (two trips reach the same slot), two rail lines leaving the
  same numbered track within two minutes (coupled partners excepted), rail line stops without a track number at
  stations that number them, crowded stops, lines that lost money last month, unused lines and stops, obsolete
  vehicles. The sidebar counts the critical and serious ones.
- **Lines** are board lines: the lines as the departure boards show them. A board line is a line number the boards
  show (`board.number`) for one kind of board; game lines with that number that share a stop are one board line (S4
  is Os091/1, Os091/2 and Os091/2a), and it runs in directions, one per destination stop the boards show
  (`board.to_halt_id`; the text varies, as the boards leave the town out at stops in that town). A direction's stops
  are those its trains leave from towards it, from every game line, then the destination. A game line whose boards
  name a different destination at almost every stop (a circular bus line) is one direction round the circle. Lines
  without trains have no boards and so no board line; they are in the game lines list. The list has each board line's
  directions, stops, headway, trains, delay, carried and profit. A board line's tabs: Overview (each direction as a
  strip with its trains, the next departures), Timetable (a direction at a time: its trips as columns, ordered by the
  first stop all of them call at, bold slots, plain learned and ~ estimated times, the arrival), Map, Trains, Game
  lines, Statistics. Chips everywhere show the board number and lead to the board line; Diagnostics keeps the game
  lines.
- **Game lines** (the Lines view's second mode, and each game line's page): one schedule of the game each; number
  chip, type, convoys, stops, headway, average delay, last month's carried and profit with a
  sparkline, coupled partners; filters for type, timetable, coupled, without convoys. A game line has tabs:
  Overview (route strip folded at the turn with the trains between their stops, coupling cards, charts),
  Timetable (trips as columns from the first timetabled stop round the schedule: bold the timetable's slots, plain
  learned running times, ~ estimated; any window of the day; under it the graphic timetable, time across and the
  stops down by distance, the way back folded onto the same axis), Schedule (stop types, track numbers, board texts,
  each stop's departure pattern, coupling marks, where trains head), Map (the line along its track: a search over
  the track tiles between its entries), Convoys, Statistics.
- **Stops**: board lines as chips, waiting and fullness, last month's passengers. A stop has tabs: Overview (board
  lines by type, the boards as saved, connections), Departures (the stop's boards drawn like the game's: the blue
  train board with time, train, line, destination and vias, track and delay, and the amber board of the other
  vehicles with "in N min"; "as in the save" shows the rows the boards showed when the game was saved, with the
  trains that take the slots, their delays and track changes in yellow; "timetable at any time" works them out from
  the schedules for any window of the day, without trains), Track layout (the track around the station tile by tile on each level,
  platforms with their numbers, signals with their kind and the direction of the trains that obey them, reserved
  track in the colour of the train holding it, the trains; hover a tile for its way, speed, signal and holder),
  Spider map (every board line from the stop followed for up to N stops, in true direction with the distance squeezed by
  a logarithm, a coloured strand per line on every leg, labels placed so they do not overlap; lines switch on
  and off), Platforms, Convoys, Statistics.
- **Convoys** (trains): the destination sign as the convoy window shows it (board number and where the trip goes,
  "Not in service" after an All off stop), state, next stop and track, delay, load, notes (coupled, waiting and why, missed coupling, hold,
  layover); filters for stuck, waiting, late, missed coupling and more. A convoy page has its details, the coupled
  pair, a small map of where it is with the track it holds, its vehicles front first and its schedule.
- **Map**: the whole network. Far out the track is a picture of every track tile; close up it is drawn tile by tile
  with stops, signals, reserved track and the trains (coloured by line, ringed red when stuck a month or more,
  yellow when waiting; far out only stuck trains show). Line routes are drawn straight between schedule entries
  until the track takes over. `#map/line/ID` follows a line along its track.
- **Towns** (with regions, villages, last month's passengers and the share that travelled; a town page lists its
  stops), **Regions** (the tree with towns and inhabitants), **Factories**, **Goods**, **Settings**.

Charts use the month just begun only as the last column; the headline figures are last month's, as the month
in the save has often just started.

## The export

Besides the sections the save's objects give (meta, settings, goods, players, lines, stops, convoys, cities,
regions, labels, factories), the keys below are the ones that need explaining.

Every stop also has `buildings` (the stop page names them): one entry per tile with a
building, `pos`, `name` (the pak object), `type` (`stop`, `extension`, `dock`, `depot`, `other`), `waytype`
(`road`, `rail`, `tram`, `water`, `air`, `monorail`, `maglev`, `narrowgauge` or null), `capacity`, `enabled`
(`passengers`, `mail`, `goods`) and `on_tram_and_road`. `station_types` comes from the same objects as the game
counts them: a road stop whose object enables neither passengers nor mail (capacity 0, or a parking or layover
object) is `truck` there although buses stop at it, so tell bus stops by a `road` building in `buildings`.

A convoy with electric and other engines (mixed traction) has `traction`
(`under_wire_electric`, `under_wire_all` or `off_wire`, null for other convoys) and its vehicles
have `idle` when an engine is hauled without pulling; `max_speed` is the top speed of the engines
that pull at that moment. Coupled trains have `coupling` (`primary` for the train in front, `joined`
for the one running behind it, null otherwise) and `coupled_with` (the other convoy's id); each lists
only its own vehicles, load and money, and the states `coupled` and `uncoupling` are the joined train
while it rides along and right after it was uncoupled. `max_speed`, `sum_power`, `traction`,
`waiting_for` and `departure` of a joined train are those of the primary, which drives both.
`uncouples_at` is the stop where a coupled pair parts (null: not coupled, or they stay coupled).
`running_late` is set for a train that missed its coupling.
`layover` (optional) is the bay a bus holds at a bus layover tile: `pos`, `bay` (0 or 1), `parked`
(standing in it; false: on its way there) and `tiles`, the tiles of the bay, `pos` first (a bus longer than a
tile holds the same bay on the tiles behind it too). A bus waiting in front of the layover for a free bay has
`waiting_for.reason` `layover_bay` with `halt_id`.
`departure_delay` is how many calendar minutes after its timetable slot the convoy left the last
stop with a timetable (0 = on time, null: none since its schedule or line last changed).
Schedule entries have `couple_line_id` (the line whose train this schedule's train joins there, or
null) and `couple_max_wait` in calendar minutes, and `departure_window`: how many minutes after a
timetable slot a train may still leave in it (null: half the gap to the next slot). `board` holds the
departure board texts of the entry: `line_mode` and `destination_mode` say what the stop sets (`inherit`:
nothing, the stops before decide; `text`; `auto`: the board's own from here; `none`: no line number),
`line` and `destination` the text set here (or null), `line_shown` and `destination_shown` what
departures from this stop show (null: worked out by the board, `""`: no line number). Schedules have `no_standing` and `no_overcrowding`
(passenger vehicles take no standing or no overcrowded passengers; no standing implies no overcrowding).
Through trains (122.24): schedules have `extra` (an extra service the route planner never uses; waiting passengers
board it when it suits them), entries `change_point` (the planner sees no ride across this stop) and `passes` with
`passes_halt_id` (the stop the train passes without stopping after this entry, planned as a change there; null: none).
City board (122.26): schedules have `city_board` (a rail schedule, a metro, listed on the stops' other board as buses
and trams are, with their stop names; its line's `board_kind` is then `others`).

What the convoy window shows under the destination is in `waiting_for` (null, or an object with
`reason`: `passing_train` with `convoy_id` and `convoy_name`, `no_free_track` / `last_free_track` with
`halt_id`, `station_entry`, `single_track`, `block_post`, `yielding` with `halt_id` (the station of the
train it lets through), `coupling_partner`, `platform_after_uncoupling`, `exit_signal` (an ordinary
platform signal is red because the block after it is taken); `held_at_platform: true` when the train
still stands at its stop position, boarding, until the platform signal ahead of it clears) and
`departure` (null, or `hour`, `minute`, `days_ahead`, `in_minutes`, `latest` when it is the end of the
maximum wait, and `ahead`, the trains of its line that leave first). `hold_marker` and `hold_divert`
are the Hold marker and a diversion to let a passing train by. Passenger vehicles have `seated`,
`standing`, `overcrowded`, `standing_max` and `overcrowded_max` (`capacity` is the seats), and the
convoy sums them in `crowd` (null without passenger vehicles), so `total_loaded` and `loading_level`
can pass the capacity and 100%. Stops give `missed` per waiting good and in `waiting_total`: waiting
passengers who missed a full vehicle and may board the next one overcrowded.

Schedule entries also have `depot` (true for a depot entry; like a waypoint it has no `halt_id`).

A line that runs coupled with another gets a card per partner line, the same on both lines: which
train runs in front, capacity together, where they couple, both timetables there, the shared stops
(with the turn at a terminus), where they uncouple and where each goes on, and the pairs coupled now.
The viewer plays the schedules forward like `convoi_t::get_uncouple_halt()`: the trains couple at an
entry of the front line at the same stop that goes on to the same next stop, and stay together while
both schedules go on to the same next stop (waypoints skipped, a depot ends it). A coupling point a
pair from another point passes already coupled is listed as a fallback. The schedule marks the
coupled stretch with a bar and notes where they couple and uncouple; the lines table has a
"Coupled with" column. The viewer also shows the stop type as the schedule dialog's letter badge,
a coupling card on convoy pages (the other train, where it parts, the whole train's vehicles front
first), the wait or departure text and badges in the convoy tables (with a filter for
coupled, waiting, late, hold and crowded convoys), and the calendar clock in the top bar.

Each city also has `limits_nw` and `limits_se` (the city limits: the box its buildings span, where
it grows) and `this_month` / `last_month` with `pax_generated`, `pax_transported`, `pax_walked` and
the same for mail (the city statistics). The settings carry `locality_factor` (the factor in use this
year: higher spreads passengers over the map, lower keeps them near home) and `locality_factor_table`
(the saved year table it comes from), `passenger_factor` (whole number, as a stock save holds it),
`passenger_factor_exact` (the factor the towns use, in steps of 1/16, e.g. 1.5) and
`station_name_on_first_tile` (stop names stay where they are when a stop grows instead of moving to its centre).

Walking links (fork, savegame 122.25): every stop has `walk_links`, `[{halt_id, cost, auto}]`: the links by hand (cost
0-8, 255 "No walk") and the automatic ones (`auto` true, cost 8); settings `walk_link_distance`. The viewer does not
show them yet.

Platforms (fork, savegame 122.18): every stop has `platform_flags` (1: cards in the "chosen stops" view, 2: track
cards show the next stop only, 4: stand cards show destinations) and `platforms`, one per station track or stand:
`kind` (`track`, `stand`, `other`), `number` (null: none), `direction` (a stand's travel direction N/E/S/W, null for
tracks), `dead_end`, `tiles`, `groups` (lines boarding there by next stop: `next_halt_id`, `next_name`, `heading_halt_id` and `heading_name` (what the
cards call the group: the next stop, or a clearly more important stop all its lines reach soon), `out` the
way they leave, `name_shown`, `lines` with `line_id`, `entry`, `number` as the line chip says and `destination`) and
`arrivals` (lines that only let passengers off there). Schedule entries have `platform`, the number of the track or
stand they stop at; convoys `platform` and `platform_state` (`planned`, `confirmed`, `changed`) for the stop they
are at or go to, null without a number.

Regions (fork, savegame 122.19): every city has `region_id` (0: none) and `region_by_hand`; `regions` lists the tree
(`id`, `parent` (0: a top region), `name`, `code`, `depth` (1: top) and `level`, the name of that level); the territory
polygons are not exported. The settings carry `region_share`. `labels` lists every marker: `pos`, `owner_id`, `text`,
`road_ribi` (the road under it: -1 none, 0 a road piece with no connection, as the village placeholders) and `objects`
(how many objects the tile holds).
Villages (fork, savegame 122.21): every city has `villages`, each with `id` (kept by its buildings), `name`, `hall` (the
hall's tile) and `buildings` (how many belong to it; the core keeps the rest).

Every table is filtered and sorted in the browser and rows are added in chunks, so a save with
thousands of stops still scrolls. The owner's 137 MB export parses and indexes in about half a second in Chrome.

Timetables and trains (fork): every schedule entry of a line has `run_time` (null, or `anchor`, the last entry
with a timetable before it, `minutes`, the calendar minutes from being ready to leave the anchor to being ready to
leave here, and `learned`, false when the game estimates it: `simline_t::estimate_run_times`, the departure boards'
times). Convoys have `schedule_entry`, the entry of their schedule they head for or stand at (the line's entries for
a line convoy).

Boards (fork): every line has `board_kind` (`trains`, `others`, `freight`: which board of a stop lists it; a line
without convoys has no goods categories and counts as freight). Every schedule entry's `board` also has `departs`:
whether the stop's board lists departures from this entry (it loads there, does not go on to another track of the
same stop first, and does not run to a siding), and then what the board shows for them: `number` (the line number,
the schedule's board text included, `Ex1/R62` as one text), `category`, `to` (the destination as the board of this
stop names it), `to_halt_id` and `via` (the "via ..." line, as the board of that kind picks the stops)
(`gui_departure_board_view_t::get_stream_texts`, `is_departure_entry`). Every stop has `boards`: per kind it serves
(`trains`, `others`) the rows its board showed when the game was saved, in order: `row`, `coupled` (the second train
of a pair leaving together, same `row`), `slot` (calendar minutes, null without a timetable), `expected`, `delay`
(minutes, -1 without a timetable), `booked`, `convoy_id` (0: a slot no train is known for yet), `train` (the train
number), `line_id`, `entry`, `number`, `to`, `via`, `platform`, `planned_platform` and `platform_state` (`planned`,
`confirmed`, `changed`). `meta.date.calendar.minutes` is the calendar minute of the save, the same count as the
board times. The boards add about 4 s and 17 MB to the owner's export.

Track (fork): `tracks` has every track tile of the map (rail, tram, narrow gauge, monorail, maglev) in compact rows.
`tiles`: `[x, y, z, ribi, way, flags, max_speed, mask, reserved_by]`: ribi the connections (N 1, E 2, S 4, W 8), way
an index into `ways`, flags 1 electrified, 2 bridge, 4 tunnel, 8 stop, 16 depot, 32 level crossing, 64 slope, mask
the directions a one-way sign closes, reserved_by the id of the convoy holding the tile (0 none). `signals`:
`[x, y, z, sign, dir, for, state]`: sign an index into `signs`, dir the signal's own direction, for the exits whose
trains obey it (`roadsign_t::applies_to`, same bits), state 0 at danger (every signal's resting aspect), 1 clear,
2 next at danger; a one-way or private-way sign of the track's own waytype is listed the same way (road signs
on a street with tram track are not: they are for the road). `ways`: `name`, `waytype`
(`rail`, `tram`, `narrowgauge`, `monorail`, `maglev`), `topspeed`. `signs`: `name`, `kind` (`signal`, `choose`,
`end_of_choose`, `pre_signal`, `priority`, `longblock`, `station_boundary`, `platform`, `block_post`,
`platform_display`, `track_sign`, `one_way`, `sign`, `signal_other`) and `autoblock`. On the owner's game (7192 ×
5403 tiles) that is 168 002 tiles and 18 172 signals, about 8 MB of a 137 MB export; the export takes as long as
before (about 18 s).

## Sample data

`sample_data.py` writes a `sample.json` with the same shape as a real export: five cities, two
players, a few dozen stops, lines and convoys, Czech names with diacritics, and the fork's fields the newer views
use (calendar, timetables with running times, platforms, regions, a tracks section laid along the rail and tram
lines). Use it to try the viewer without a save.

```
python3 sample_data.py           # writes sample.json next to the script
```

The viewer treats every field except the section arrays as optional, so an export that fills in less
than the schema describes still opens.
