# Save viewer

A single HTML page that reads the JSON a Simutrans save exports and shows it as tables and a map.
No build step, no libraries, no network access. Open the file and drop the JSON on it.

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

## What the tabs show

Overview has the save name, pakset, game version, in-game date and map size, a row of counts, and
one line per player with cash, net wealth, monthly revenue and profit, and how many lines, stops and
convoys they own.

Settings lists every entry of the `settings` block as a setting and value pair, with a text filter.

Lines lists every line with its owner, type, state, convoy and stop counts, and this month's
transported amount, revenue and profit. Filter by text, owner or type, and sort by clicking a header.
Opening a line shows its schedule as an ordered list (waypoints are marked as such, stops link to the
stop page), the convoys running on it, and a table of the last twelve months.

Stops lists every stop with owner, station types, capacity and waiting amounts for passengers, mail
and goods, the happy, unhappy and no-route counters, and the number of lines and convoys. The detail
page adds the tile count, the waiting goods per type, the lines and convoys that serve the stop, its
direct connections, and the monthly statistics.

Every stop also has `buildings` (export only, the viewer does not show it): one entry per tile with a
building, `pos`, `name` (the pak object), `type` (`stop`, `extension`, `dock`, `depot`, `other`), `waytype`
(`road`, `rail`, `tram`, `water`, `air`, `monorail`, `maglev`, `narrowgauge` or null), `capacity`, `enabled`
(`passengers`, `mail`, `goods`) and `on_tram_and_road`. `station_types` comes from the same objects as the game
counts them: a road stop whose object enables neither passengers nor mail (capacity 0, or a parking or layover
object) is `truck` there although buses stop at it, so tell bus stops by a `road` building in `buildings`.

Convoys lists every convoy with its line, state, vehicle count, loading level, load against capacity
and this month's profit. The detail page lists the vehicles and, for a convoy that runs without a
line, its own schedule. A convoy with electric and other engines (mixed traction) has `traction`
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

Map draws the whole map extent on a canvas: cities as labeled dots, stops as small squares, and each
line schedule as a polyline in the color of its type. Drag to pan, use the wheel or the plus and
minus buttons to zoom, hover a stop or a line to see its name, click one to open it. The checkboxes
in the toolbar turn line types, stops and city labels on and off.

Cities, Factories and Goods are plain sortable tables.
Each city also has `limits_nw` and `limits_se` (the city limits: the box its buildings span, where
it grows) and `this_month` / `last_month` with `pax_generated`, `pax_transported`, `pax_walked` and
the same for mail (the city statistics). The settings carry `locality_factor` (the factor in use this
year: higher spreads passengers over the map, lower keeps them near home) and `locality_factor_table`
(the saved year table it comes from), `passenger_factor` (whole number, as a stock save holds it),
`passenger_factor_exact` (the factor the towns use, in steps of 1/16, e.g. 1.5) and
`station_name_on_first_tile` (stop names stay where they are when a stop grows instead of moving to its centre).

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
thousands of stops still scrolls. Links between lines, stops and convoys go through the URL hash
(`#line/17`, `#stop/5`, `#convoy/3`), so the back button works.

## Sample data

`sample_data.py` writes a `sample.json` with the same shape as a real export: five cities, two
players, a few dozen stops, lines and convoys, Czech names with diacritics. Use it to try the viewer
without a save.

```
python3 sample_data.py           # writes sample.json next to the script
```

The viewer treats every field except the section arrays as optional, so an export that fills in less
than the schema describes still opens.
