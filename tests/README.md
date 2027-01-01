# Fork tests

Headless scenarios for the fork's rail and road features. Each scenario builds a small layout with the
game's own tools (or works on a loaded game), runs the simulation without a window and checks what the
trains and buses did. The harness is compiled into every build as the batch mode `-forktest SCRIPT`
(`tests/fork_test_harness.cc`), so it keeps compiling with the code it tests and cannot get lost.

Run them before committing a change to rail or road behaviour, and add a scenario for every fix of a
lock or jam: it must fail on the build without the fix and pass with it.

## Running

```
make -j20                       # or the MSYS2 build, see CLAUDE.md
tests/run.sh                    # every scenario, 4 at a time
tests/run.sh chained_lt_4       # some of them
tests/run.sh -e OTHER.exe       # another build (e.g. an older commit, to see a test fail without a fix)
tests/run.sh --clean            # remove the work dirs
```

Git Bash on Windows, bash on macOS (the SDL2 build runs with `SDL_VIDEODRIVER=dummy`). It prints one
line per scenario, PASS or FAIL, the `FAIL`/`ERROR` lines of the failed ones, and exits 1 if any failed.

- The scenarios use the owner's pak128.cs (vehicles and signals named in them): `PAKSET` points at it,
  default OneDrive's `Games/Simutrans/pak128.cs` (`D:\OneDrive\...` on Windows, `~/Library/CloudStorage/
  OneDrive-*` on a Mac).
- Each scenario runs in a work dir of its own under `TESTS_WORK` (default `%LOCALAPPDATA%\simutrans-fork-
  tests`, on a Mac `$TMPDIR/simutrans-fork-tests`): copies of `simutrans/config`, `text`, `font` and
  `themes`, `tests/simuconf.tab` (calendar at 480 minutes a month; nothing of the owner's simuconf), the
  scenarios and layouts, and a link (junction) to the pakset. The log is
  `TESTS_WORK/NAME/scenarios/NAME.txt.log`. The work dirs are kept out of the repo so that no
  `git clean` walks into the pakset through that link; remove them with `--clean`, which unlinks the
  pakset first. Never delete the pakset link with a tool that follows junctions.
- One scenario takes a few seconds: the worlds are tiny.

## Scenarios

| Scenario | Checks |
| --- | --- |
| `chained_lt_3`, `chained_lt_4` | Two station boundaries in a row (Vršovice -> ONJ, 2026-10-30): a train for the yard does not refuse it because the train on its planned track waits to leave. Fails before 0c1ad07. |
| `lt_entry_main_3`, `lt_entry_main_4` | A single-track stub between two station boundaries entered through a plain signal (Vršovice from Eden and ONJ, 2026-10-30): the signal acts as a platform signal, so no train waits on the stub for a track at the station. Fail before the fix. |
| `lt_entry_p_3` | The same stub entered through a P: the layout way to the same result, passes on older builds too. |
| `station_tracks_tram` | A tram stop in a train station's halt is no track of the station for the train rules (`expect_tracks`). Fails before the fix. |
| `freight_ramps_lock` | Goods ramps beside a station's passenger tracks are no free track for a passenger train in the last free track rule and the lock checks (Hradčovice and Uherský Brod, line 341, 2026-12-02): an eastbound train waits with "Keeping the last track at B free" while C's passenger tracks hold westbound trains waiting for B. Fails before (B and C lock after 140 minutes). |
| `throat_stop_cross` | The Čachovice lock (`layouts/throat_stop.inc`, line 062, 2026-12-21): a passing train claims a track whose way in crosses a platform in the throat, then a train passes its `P` onto that platform; now that `P` starts its single-track section and it waits there. Fails before (the train on the platform waits for the line, the passing one at the boundary for the platform: 10 and 5 stops in 6 hours). |
| `throat_stop_leave` | A stop in a station's throat (`layouts/throat_stop.inc`, Čachovice turned, 2026-12-21): a train stopping on the platform between the station boundary and the platform signals gets its section at the `P` before the platform, a track claimed at the next station. Fails before (W full, the train from the throat stands at W's boundary: 5 and 3 stops in 6 hours). |
| `throat_stop_blockpost` | The same with block posts: a train holding the section from the far end while it stands at the throat stop keeps the line, so nobody enters from the other end and meets it at the posts. Fails with `get_opposite_section_holder` taken out (locked from minute 54). |
| `throat_stop_claim` | No track on another train's claimed way in: a follower does not claim the throat platform the passing train ahead must cross. Fails with `on_claimed_way_in` taken out (locked from minute 123). |
| `rebuilt_track` | The single track ahead rebuilt while a train is on its way to the platform signal before it (Němčice nad Hanou, 2027-01-01): it gets a new route there; three changes, with one and two trains. Fails before (the train waits "for the single track" for good: 4 stops instead of 18). |
| `waitstation_off_platform` | The station a train waiting at a platform signal off the platforms is named after in "Letting a train from X through" (Čachovice, 2026-12-21: "?"): the first stop on its way before the station boundary (`expect_waitstation`). Before: no stop under its route start, front or rear. |
| `platforms_basic` | Platforms: a station's tracks numbered across, the lines on each by next stop, stands per travel direction (one bus learned the other way than the guess), a bay, typed numbers kept through save and load and turned with the map when it rotates. |
| `platforms_changed` | Platforms: a train standing on its track is confirmed there; one the choose signal sends elsewhere shows changed, as on the board. |
| `platforms_road_change` | Platforms: a dead-end stand becomes a through stop when its road goes on (no stop tile added); its number stays on one of the two stands, also after save and load. |
| `platforms_switch_number` | A board text with two line numbers (`Ex1/R62`, the Ex1 trains that are also R62 between Ostrava-Svinov and Návsí) gives a chip for each on the cards; `S7/1` stays one number (2026-12-06). |
| `platforms_board_number` | One line under two numbers (a board text) boarding at one stand with the same next stop shows both chips (Praha, Avia Letňany: 195 and 158). Fails on the build before (2026-11-23). |
| `sign_stand_change` | Two stands of one stop: a bus that lets everybody off on one (All off) and boards on another is not in service on the way (Praha, Kačerov); a bus that boards on both (no All off) shows its trip and is listed with its next stop at both. Fails on the build before (2026-11-22). |
| `platforms_number_stands` | Platforms: "Stands 1, 2, 3" / "A, B, C" number the stands as you read the map; a click keeps the numbers already there and fills only the gaps, Shift+click (`all`) numbers every stand anew; save and load. |
| `platforms_heading` | Platforms: a card names the nearest clearly more important stop ahead of all lines of a group (Poliklinika Černý Most -> Rajská zahrada), else the next stop; the group stays the lines with that next stop. |
| `platforms_alloff_ahead` | Platforms: a stand whose line stops next at an All off or Terminal stand of the same stop gives the line with this stop as the destination (Praha, Kobylisy: 162/169 at stand L, then All off at D: "162 169 > Kobylisy"), only an arrival when it is the same stand; with a Regular stand next it shows at both. Fails before 2026-12-29. |
| `platforms_starts` | Platforms: a stand's card without destinations gives them for the lines whose trip starts there (Praha, Divoká Šárka: the 108 comes in at an All off stand and boards at another; 59 and 191 run through), not when it is the stop the card names. Fails before 2026-12-02. |
| `coupling_r18` | Coupling and parting of two lines every hour (R18 at Staré Město). |
| `coupling_s4` | A unit coupled for part of the way only, left and taken back at the far station (S4 Kralupy). |
| `coupling_meet` | The primary turns back where the joined train goes on, and the returning train comes in while the outgoing one still stands behind the primary (R10 at Hradec Králové, 2026-12-16): they couple there and leave on time. Fails before (never coupled there, 15 and 36 minutes late). |
| `coupling_missed_loop` | A primary that left alone because no train was due does not make the next joining train leave at once in that old slot (2026-12-16). Fails before (46 minutes late). |
| `coupling_remove_both` | Both trains of a coupled pair removed in one step (2026-12-28), also when the joined one led a pair before: both gone, no crash; only the joined one removed: the other runs on and couples again. Crashes before. |
| `street_signs_facing` | One way, no entry, both and roundabout signs on 4 straight pieces and 8 bends (2026-12-28): the picture that faces the driver who reads it, behind or in front of the vehicles; a road laid on round a corner, save/load, the map turned. Uses `addons/`. Fails before (no entry a quarter off on bends). |
| `double_picture` | An image with a picture at double size shows it at the four zooms above 1/1, at the same place and size, and its normal one at the others; an image without one is unchanged (2027-01-01). Fails with the picture left out. |
| `zoom_in` | The closest zoom, 3/1 (2027-01-01): hills drawn from normal zoom to 3/1 over a marked screen leave no holes between the tiles. Fails when the corners of outlines are cut without filling the neighbour's. |
| `autoblock_green` | The last autoblock before a main signal (2027-01-01) is green for a train whose way on is free: before a plain signal with a level crossing in between and before a choose signal; yellow when the station is taken. Fails before (always yellow). |
| `long_cars` | Trains with cars longer than a tile (2027-01-01) leave stops in all four directions, and with the rear in a curve, without jumping ahead or back; saved and loaded; no free tile under a train. Fails before (33 jumps ahead, 3 back). |
| `layover_cluster` | Timetabled buses in a cluster of dead-end layover bays: every bus parks, no bay errors. |
| `layover_side` | Layover tiles beside the lane with through buses driving past both ways. |
| `layover_gate` | A bus queued at the only way into a layover takes the bay of a bus behind it (Praha-Uhříněves, 2026-11-02): every bus parks. Fails before the fix. |
| `layover_gate_near` | A bus queued for one layover tile takes a free bay of the tile in front of the gate. Fails before the fix. |
| `layover_waypoints` | A bus with a waypoint before its layover (Pelhřimov, ICOM, 2026-12-03) follows it and then takes a free bay of another tile of the area; queued, it waits in front of that area, not in front of another stop's layover tile on the way. Fails before the fix. |
| `layover_stand_other_tile` | A bus set down in a stand bay whose dead-end layover tile is full takes a waiting bay of another tile of the stop (Tábor, aut.nádraží, 2026-12-08: it only queued for its own tile, half an hour beside 16 free bays). Fails before (queued every hour, never in the other tile). |
| `layover_stand_wait` | Every waiting bay taken: a bus set down in a stand bay waits in its stand until one is free, never queues in the lane in front of the layover (the owner, 2026-12-08, bus stations only). Fails before (queues). |
| `layover_gate_dead_end` | A bus queued in front of a full dead-end layover tile takes a bay freed on another tile of the stop, though the way turns in the dead end (Tábor, 2026-12-08). Fails before (waits for its tile). |
| `layover_long_pair` | 24 m buses (line 59, Praha, 2026-11-07) park in a bay of two layover tiles in a row; short buses take the single tile beside it, never the pair. Fails before. |
| `layover_long_west` | The same heading west (the front stops halfway, the rear on the second tile), with save/load and rotation while parked. Fails before. |
| `layover_long_row` | A row of three layover tiles: long buses pull up to its end, a short bus takes an end tile, not the middle one. Fails before. |
| `layover_long_deadend` | A long bus at a layover of dead ends only stands in the lane and keeps running, short buses park. Passes before too. |
| `standbays_pulse` | Stand bays (the Pelhřimov plan, 2026-11-29): 21 stands on 2 × 7 tiles, a departure on every stand within 12 minutes, terminating buses waiting in waiting bays, through buses: every bus in its own stand bay, nobody loading in the lane, every departure within a minute. Uses the test objects in `addons/`. Fails before. |
| `standbays_setdown` | Buses set down at a stand (All off) and then wait (Hold) on one waiting tile at the same minutes: each gets a waiting bay (the gate gives a free one on another tile), none holds in the lane, every departure within a minute. Fails before the fix. |
| `timetable_first_late` | The first bus of a new line (`freshline`) waits for a whole slot at its first stop, but at the next one, 2 minutes late after leaving in its slot, it leaves late in that slot instead of waiting a whole interval (the owner, 2026-12-03). Fails before (1 stop by minute 65, not 3). |
| `timetable_first_dwell` | The other side: that bus, coming to the next stop while a slot there that opened before it left the first stop is still open (a 45 minute window), waits for its own slot instead of leaving 32 minutes late every hour (the rule of 2026-10-10). Fails with the first version of the fix above. |
| `timetable_slot_before_anchor` | A train never leaves in a slot at or before the one it left its last timetabled stop in (S99 at Benešov, 2026-12-17; one-way loop `layouts/loop.inc`). Fails before (40 minutes late at S every round). |
| `timetable_terminal_hidden` | At a Terminal stop of a line with a hidden interval, a train without delay waits for the next slot instead of leaving late in the one that opened before it came (S9 at Milovice, 2026-12-17). Fails before (4-5 minutes late at S). |
| `route_off_front` | A train whose new route does not start under its front vehicle (the owner's game stopped on that assert, 2026-12-04; on 2026-12-08 the guard laid Os 19422 out on such a route, at a bus stop 30 km away: a route search overwritten by another in the `sync_step` of its `INT_CHECK`, timing-dependent and not reproduced here): `offroute` sets it up three times with a second train on the line, `drive_to()` searches again instead of laying the train out (no "set on it anew"), both run on, nothing stands still, a message and a `route-fixes.txt` line each time. Tests the guard; with the old assert it stops the game. |
| `standbays_pullout` | A bus in a stand bay leaves on time past a later bus loading in the lane beside it (it pulls out in front of it). Fails before (11 min late). |
| `regions_share` | Regions (2026-12-02): out-of-town passengers by ring (rest of okres, kraj, country, map), each taking half of what is left times min(1, ring population / own), an empty middle ring inward, a lone town outward; the shares against a second implementation, 100,000 drawn destinations, a V-shaped border without gap tiles, a town founded later, a town moved with its ground and undone, a 122.21 save with a town apart from its tile moving its ground at load, a new import starting over, save/load, rotation. Fails before (no regions; then the gap, the late town and the migration). |
| `confirm_dialogs` | The schedule window's "Duplicate" (all entries again at the end) and "copy backward" ask first, 2026-12-11: Cancel and Esc change nothing, the button and Enter do it once, closing the window closes the question. Fails before (no question). |
| `regions_edit` | Editing regions (2026-12-02): the editor's real tool painting a 3-wide brush along a fast drag without holes, Shift giving tiles back to their region at the snapshot, undo, Ctrl+click and the town window's badge moving a whole town, the outline filling only land of no region, a first sub-region taking its parent's land and towns, refusals (cycle, under a region with land, merges across levels, a ninth level, a 256th region with land), merging a bottom and a middle region, save/load after a merge, the Regions window. Fails before (no editing). |
| `villages_basic` | Villages (2026-12-02): placeholder village centres become halls (half the town hall, far-reach customers, limits untouched), a marker that is no plain name stays, every building with its nearest hall, save/load, rotation, a hall torn down, revert. Uses `addons/`. Fails before. |
| `roundabout_circle_3x3`, `roundabout_circle_5x5` | Buses on a one-way roundabout waiting for each other in a closed circle (Praha, Jižní Město, 2026-12-20: four on the corners of a 3x3 rondel, 100 behind them) move up: one goes first onto the free junction. Fail before (locked in the first hour). |
| `roundabout_long_mix`, `roundabout_blocked_exit`, `roundabout_uneven` | The same with 24 m buses, with a stop waiting for a full load right after one exit, and with 12 buses on two lines and 2 on the others (Codex review). Fail before. |
| `villages_move_hall` | A village hall moved to another tile keeps its village (id, name, 17 buildings reassigned into it), its name moves along, the old tile is empty; onto the town hall it is refused; save/load (2026-12-20, Kamenice). Before: no move. |
| `walk_links_route` | Walking links (2026-12-12): no route between two lines whose end stops are 4 tiles apart; with a link of 0 the route of a merged stop, a passenger at P walking to Q for C, a ride arriving for a house near the other stop; a link of 4; automatic links within 4 tiles (not 3), never a walk-only trip; No walk. Fails before. |
| `walk_links_flow` | 60 passengers ride, walk across a 0 link and ride on, both lines carry all of them; the link after save/load, gone in a 0.122.23 save; merged gives the same route. Fails before. |
| `walk_links_gui` | The stop window's tool: Link to stop from P clicking Q (link of 3), Split off of a merged stop's distant tile, the Walking tab drawn (screenshots), its button switching the tool on and off with one click each. Fails before. |
| `route_exact` | The exact route search: the stock search closed a stop first met at no better weight than the best destination so far and picked a route of 30 over one of 28; fails with that close put back. |
| `walk_links_split` | Split off of a merged "P [R1] <01> / Pečky, Q": two stops named by the parts, 0-linked, the same routes, 30 passengers arrive, save/load. Fails before. |
| `villages_tools` | Village names with okres codes, reassigning buildings into a village and a hall with its village into another town, a new village renamed, other look, removed, converting again keeps hand reassignments, a new stop's name, save/load. Uses `addons/`. Fails before. |

Layouts shared by several scenarios are in `layouts/` and read with `include`. Test objects that are in no pakset
(placeholders for fork features) are in `addons/` (built from `tools/fork-*`); a scenario that needs them names them in a
line `# addons: NAME ...`, and `run.sh` puts them into its work dir's `addons/pak128.cs/` and starts the game with
`-addons`. Other scenarios run without them.

## Writing a scenario

A scenario is a text file of commands, one per line; `#` starts a comment. Start it with a comment that
says what it checks, which feature or fix it guards and what the expected outcome is. End it with
`expect` lines: the log's last line is `RESULT PASS` only when every expect held and no command failed
(`ERROR`). Keep it small and quick; make the trains frequent rather than the run long.

Building a world:

- `newworld W H` flat empty map; `waydesc NAME` the way for `track X1 Y1 X2 Y2` (a straight piece, or a
  route between the two tiles); `wire rail|tram X1 Y1 X2 Y2` catenary
- `stations NAME X0 X1 Y` a row of station tiles, built west to east (a row whose first tile touches no
  halt becomes a halt of its own: build the touching part first), `vstations NAME X Y0 Y1`, `station`
- `sign NAME X Y DIR` a signal or sign applying to trains heading DIR (N, S, E, W, B = both)
- `depot NAME X Y` at a track end; `list ways|depots|stations|signs|vehicles|road|tram` names in the pakset
- `line NAME` / `tramline` / `busline`, then `stop X Y MINLOAD WAIT TYPE` (TYPE R, T, A, L, U, H as in
  the schedule dialog), `timetable INTERVAL OFFSET [WINDOW]`, `boardline TEXT|auto` (the line number boards show from there on) and `couple LINE MAXWAIT` for the last stop, `endline`
- `sign NAME X Y DIR` also places road one-way signs (DIR: the one way through the tile)
- `vehicles NAME...` then `convoy DEPOT_X DEPOT_Y LINE COUNT` (named LINE#1, LINE#2, ...)

Running and looking:

- `run MINUTES [VERBOSE_EVERY]` calendar minutes; `run_until NAME STATE MAXMIN`
- `watchpassed X Y`, then `expect_passed X Y green|yellow OP N`: how often a train's head went past that autoblock while it showed
  this (it turns red then); `seed N` other random numbers, to see how much two runs of a real save differ by chance
- `jumpwatch on`, then `expect_jumps ahead|back|hole OP N`: how often a rail train moved other than by driving while it kept its
  direction (three tiles or more ahead in one step, or back), or had a tile between two cars that it had not reserved. A save or load of a
  big game takes real time in which trains drive on, which counts as jumps too: judge such a run without it.
- `stuck` rail convoys that did not move since the last `stuck`; `summary` per convoy counters
- `events on|off`, `stops on`, `waits on` (log every wait text change), `baywatch on` (bus bays: a line per
  change with the bay's tiles and, parked, where the vehicles stand; two buses in one bay, or a long bus with a
  section off its bay, is an error)
- `traffic on` logs every convoy's arrivals (`ARR`), departures (`DEP`, with the delay, `joined` for the rear train of a pair), couplings (`CPL`) and
  partings (`PRT`) as `KIND minute id N line N entry N at x,y,z`, to compare two runs on a real save. The minute is the one of the check after it, so
  up to 1 more than the slot; two games writing to one work dir mix their logs.
- `view X Y` centres the view on a tile; a `save` keeps it, so the save opens there in the game window
- `layovers X0 Y0 X1 Y1` lists the bus layover tiles in the box (kind, layout, road directions, stop, a bus parked)
- `diag NAME|ID` state, section, claim, schedule and route with reservations; `tiles X0 Y0 X1 Y1`,
  `dump X0 Y0 X1 Y1` an ASCII map, `res`, `signs`, `bays`, `roadjam`, `linelayout`, `stationmaps`
- `save NAME`, `load NAME`, `lineedit`, `stoptype`, `retarget`, `delcnv`, `todepot`, `gotoentry NAME IDX` (the convoy goes to that schedule entry now), `intodepot NAME [start]` (into its home depot from wherever it stands, e.g. a train left on a road tile; `start` starts it again on its schedule), `rotate`, `remove`,
  `pax`, `loads`, `snap` (screenshot; zoom 0 is 2/1, 3 normal, 9 is 1/8, -1 is 3/1), `expect_nozoomgaps X Y`, `freeplay` (building needs no money), `night 0..8` (how dark it is drawn), `hoverscan` (platform cards under the mouse must not blink) and more: see `run_command` in `fork_test_harness.cc`. On a loaded game,
  `useline ID NAME` names a line for them, `freshline NAME` makes a line count as just made (as the line tool does: first trains wait for whole slots), and `lineedit NAME interval IDX MINUTES OFFSET` sets an entry's
  timetable (0: none) and `lineedit NAME couple IDX WAIT 0 LINE` its "Couple with" (WAIT 0: none), `window IDX MINUTES` its "Leave up to", `offsets IDX INTERVAL OFFSET ALSO[,ALSO...]` a timetable with "Also at" times, `type IDX 0 0 R|T|A|L|U|H` its stop type; `copyline NAME NEW` makes a new line without trains from its schedule; `lineedit NAME insert IDX X Y [Z]` takes Z for a stop above or below the ground (an elevated station). A convoy is named
  by part of its name (one word: arguments split at spaces) or as `id:ID`; `#` starts a comment anywhere
- Walking links (`documentation/fork-features/walking-links.md`): `walklink X1 Y1 X2 Y2 COST|block|remove`, `walkdist N`,
  `split X Y [X Y]...` (Split off), `paxroute`/`expect_paxroute SX SY DX DY [ok BOARD>NEXT|walk|none]` (a new passenger
  from the stop on SX,SY to the tile DX,DY), `paxreroute`/`expect_paxreroute` (one waiting there), `paxto SX SY DX DY N`,
  `expect_paxleft OP N`, `expect_transported LINE OP N`, `expect_haltname X Y NAME`, `waiting`; on a real save
  `reconnect` (all connections now), `routebench N R SEED [FILE [CX CY CR]]` (time per route search, a line per trip to
  compare builds), `routefile IN OUT` (the trips of such a file again), `maxhops N`, `signs PATTERN [MINUTES]`,
  `checkwaiting [MAX]` (packets whose next stop their stop does not serve), `checkresumable N`, `checkstatic N`; the
  stop window: `walktool pick X1 Y1 X2 Y2 COST|split X Y X2 Y2`, `framesnap walk:X:Y FILE`, `expect_walkpick X Y 0|1`
- `ltentries` lists every signal (no P or block post) that leads onto a single-track section through a
  station boundary, so it acts as a P (useful on a real save)
- `standwatch on` counts the minutes rail convoys stand (not loading) per front tile; `standreport` lists them
  (`STAND x,y,z minutes times`) with the total and the stops done, to compare two builds on a real save

Checking (each failed one logs `FAIL ...` and makes the result FAIL):

- `expect PATTERN FIELD OP N`: the convoys matching PATTERN together. PATTERN is `*`, part of a convoy
  name, or a line name. FIELD: `stops`, `couplings`, `claims`, `holds`, `follows`, `parks` (summed),
  `offstation` (longest stand outside a station, minutes) or `sectionwait` (longest wait at a platform
  signal or station boundary), which take the largest. OP: `>=`, `<=`, `==`, `>`, `<`.
- `expect_each PATTERN FIELD OP N`: every matching convoy.
- `expect_convoys OP N`: the number of convoys in the game.
- `expect_stuck OP N`: the count of the last `stuck` (call `stuck` before the run and after).
- `expect_parkedat PATTERN X Y OP N`: how often the matching convoys parked in a layover bay with their front at
  X,Y (`baywatch on`). With `baywatch on`, `expect` also takes `stands` (parks in a stand bay), `waits` (in a waiting
  bay of a stand tile), `lanes` (loaded in the lane at a stand tile), `queues` (waited queued in front of a layover), `standwaits`
  (waited in its stand bay for a layover bay) and `maxdelay` (the largest departure delay,
  minutes; for trains with `stops on`); a bus parked in a bay of the wrong role or side, or away from its stop, is a `BAY-ERROR`.
- `expect_front PATTERN X Y`: some matching convoy has its front vehicle on that tile now.
- `expect_waitstation PATTERN NAME`: the station a waiting train is named after in "Letting a train from X through".
- `expect_state PATTERN STATE` (e.g. `LOADING`, `CAN_START`) and `expect_wait PATTERN TEXT...` (part of
  the wait text the convoy window shows): some matching convoy, now.
- `expect_tracks X Y OP N`: the tracks the single-track and keep-a-track rules count at the halt on that tile.
- `platforms X Y` lists the platforms of the stop on that tile (kind, number, tiles, travel direction, lines by next
  stop with destinations and the arrow); `platformnumber X Y D TEXT` gives the platform with tile X,Y (a stand: travel
  direction D, N/E/S/W; `-` for a track) a number (`-`: none); `cardview 0|1|2` sets the card view (off, chosen
  stops, all stops) for `snap`; `haltname X Y NAME...` renames the stop on that tile; `platformsign NAME X Y DIRS
  [ctrl]` puts a platform display or track/stand sign (tools/fork-platforms; needs its pak as an add-on and
  `-addons`) on a stop tile, turned to DIRS (E, W, EW, ...), or with `ctrl` on every track or stand of the stop.
- `expect_platform X Y D NUMBER` (`-`: no number) and `expect_lines X Y D TEXT` (`Ex1,RJ>Olomouc|S3>Bělotín`,
  arrivals as `arr:79`): the platform with that tile and travel direction.
- `expect_platform_state PATTERN STATE NUMBER`: some matching convoy leaves its current stop from that platform
  (`*` any) as the boards show it: `planned`, `confirmed` or `changed`.
- `numberstands X Y digits|letters [empty] [all]`: the Platforms tab's "Stands 1, 2, 3" / "A, B, C" for the stop on that tile,
  through the platform tool; `empty` also the stands no line uses, `all` every stand anew (Shift+click).
- `expect_card X Y D [dest] TEXT`: what the card of that platform says at the normal zoom, `dest` in the form with
  destinations (`platform_cards_t::get_card_text`: chips by spaces, a destination in brackets after its run, `>` the
  arrow and the name, cells by `|`, `arr:` the arrivals; `20 26>Nádraží Veleslavín|108 (Dejvická)>Nádraží Ruzyně`).
  `platformflags X Y FLAGS` sets the card forms of the stop (`haltestelle_t::PLATFORMS_*`, 4 stands with destinations).
- `expect_heading X Y D TEXT`: the groups of that platform as `next>heading|next>heading` (the heading is what the cards
  call the group).
- `expect_sign PATTERN TEXT...`: some matching convoy shows TEXT in the destination of its sign (over the vehicle
  and in the convoy window), `-` for none ("Not in service").
- `expect_display X Y D TEXT`: the platform display of that platform (and its platform window) shows TEXT in
  `line destination` (`-`: nothing).
- `expect_board X Y trains|others has|lacks|show TEXT`: a row of that board of the stop on the tile shows TEXT (`_` for a
  space) in `number | train | destination | via` (`lacks`: none does; `has -`: no rows; `show -`: list the rows with
  their line and convoy). `cityboard NAME 0|1` puts every line whose name starts with NAME (also after a load) and
  its convoys on the city board; `linename LINE NAME...` gives the line made as LINE a name with spaces.

Vehicles and signals must exist in the owner's pak128.cs. Diesel trains need no catenary: e.g.
`VZ-CeskeDrahy-843-najbrt2-843 VZ-CeskeDrahy-843-najbrt2-043 VZ-CeskeDrahy-843-najbrt2-843` (3-car
railcar, 110 km/h, 3 tiles), `VZ-AZDPraha-810-modrozluta-810` (railcar, 80 km/h, 1 tile),
`1Benst162t Passagierwagen Passagierwagen` (150 km/h, 2 tiles). Buses: `Road_050`,
`CZR-Stops-ODIS_Bus-Empty-L`, `roaddepot_2000`, `CZ-ODIS-SOR_BN95-Green`.

On a copy of a real save: `sim.exe -use_workdir -singleuser -objects pak128.cs/ -nosound -nomidi
-load NAME -forktest SCRIPT` in a work dir that has the save in `save/` (pass `-load` on the command
line; `load` in the script does not find a bare name).

## To rebuild

Until 2026-10-30 the scenarios lived in Claude's temporary folders, and a cleanup deleted them: about
39 that every rail change was checked against, comparing the logs of the old and the new build. They
are described in documentation/fork-features/, feature by feature; rebuild them here when the feature is next touched:

- Regions: `town NAME X Y CITIZENS`, `regions FILE`, `regionshare N`, `regionborders DEPTH`, `settownregion NAME
  REGION` (the town and its ground), `undoregion`, `townground NAME`, `forcetownregion NAME REGION` (as a 122.21 save
  could have it), `addregion[!] NAME PARENT|- [CODE]`, `moveregion[!] NAME PARENT|-`, `mergeregion[!] NAME TARGET`
  (`!`: a refusal expected), `renameregion`, `expect_parent NAME PARENT|-`, `expect_regiontiles NAME OP N`,
  `landsnapshot`, `regiontool brush|outline REGION [SIZE]`, `toolclick X Y [ctrl|shift]`, `tooldrag X0 Y0 X1 Y1
  [shift]`, `querytool`, `citybadge NAME` (the town window picking), `townregions` (every town's region), `manyregions N X Y REFUSED`, `regionsnap X Y ZOOM REGION MODE HX HY FILE`, `destshares`, `destsample NAME N TOL`, `expect_destrule NAME`, `expect_destring NAME RING OP PERMILLE`,
  `expect_regionat X Y NAME|none`, `expect_townregion NAME REGION|none`, `expect_nogaps X0 Y0 X1 Y1 [HOLE]`,
  `regiongaps [BOX]`; screenshots `citysnap NAME FILE [TAB]`, `mapsnap FILE`, `framesnap citylist|regions|halt:ID FILE` (halt: a stop's window on its departure board tab),
  `villagesnap FILE VILLAGE` (BMP files). Details in `documentation/fork-features/regions.md`.
- Windows, without touching the real screen: `openline NAME` (the line's schedule window), `openlist NAME` (Line
  Management at that line), `winclick X Y` (left click at a point of the display, 704x560), `winkey CODE` (13 Enter,
  27 Esc), `winsnap FILE`, `expect_windows N`, `expect_lineentries NAME N`.
  Road signs on a loaded game: `countsigns` (`SIGNAT NAME X,Y,Z dir D own N flags F min KMH ways R` for every road sign: what it does and where
  cars may leave its tile; then `SIGNCOUNT NAME N`),
  `streets` (each one-way street from junction to junction with its signs: O one way, N no entry, C both in one, R roundabout;
  small letters stand against the traffic; `wrong N`: arms at the far end that bring cars, who could enter against the traffic), `signbends` (these signs on straight tiles and bends),
  `swapsign X Y Z OLD NEW` (exchanges a sign in place for one that does the same, refuses anything else),
  `mksign NAME X Y DIR` (a road sign, the traffic comes from DIR, `NS` for a sign for both directions; replaces the sign there), `expect_signface X Y BACK FRONT` (its pictures behind
  and in front of the vehicles: `i0`-`i3` for traffic from N, S, W, E, `p0`-`p7` the parts of a combined sign, `-` none).
- Through trains and extra services: `paxr X Y DX DY N` (passengers routed by the planner, unlike `pax`), in a line
  `changepoint` (the last stop added), `passes X Y` (after the last stop added), `extra` (the line); `expect_route X Y
  DX DY yes|no`, `expect_via X Y DX DY VX VY OP N` (waiting for D with next stop V), `expect_aboard NAME VX VY OP N`,
  `expect_through NAME OP N` (aboard past their planned change), `expect_waiting X Y OP N`, `expect_entry NAME IDX CP
  PX PY EXTRA`; on a loaded game `setextra LINEID [0|1]`, `linerides LINEID`, `extraonly` (extra lines and the stops of only extra
  services) and `linesnamed TEXT` (lines by name; each stop's lines, links, waiting). Details in
  `documentation/fork-features/through-trains.md`.
- Villages: `placeholder X Y NAME`, `villages convert|dry|revert`, `villageinfo`, `villagestats`, `expect_village`,
  `expect_villages`, `expect_hall`, `expect_hallnamed`, `expect_nearest`, `marklimits`/`expect_limits`,
  `expect_placeholder(s)`, `removehall(named)`, `villagereassign`, `townreassign`, `newvillage`, `villagetool`,
  `expect_shown`, `expect_boxvillage`, `stopin`, `expect_stopname`, `renametown`, `expect_townshown`, `minisnap`.
  A deleted town back from an older save: `towncapture FILE NAME...`, `townrestore FILE [apply]`, `townverify FILE` (`documentation/fork-features/save-tools.md`).
  Road listings of a box on any save: `roads X0 Y0 X1 Y1` (grid and tiles in the log), `roadsjson X0 Y0 X1 Y1 FILE`; track the same way with `railsjson X0 Y0 X1 Y1 FILE` (rail, tram, narrow gauge, monorail, maglev: way, speed, electrification, stops, depots, crossings, and each signal or sign with its kind and the exits whose trains obey it, `signal_for`/`sign_for` by `roadsign_t::applies_to`). `killcnv NAME|id:N` takes a train out (to test whether a locked save runs on without it). `offroute NAME` makes the train's routes start a tile ahead of it until the guard catches one (the guard in `can_go_alte_richtung`, `documentation/fork-features/crash-rescue.md`); `expect_messages TEXT OP N` counts the news messages that contain TEXT (`_` for a space). Details in
  `documentation/fork-features/villages.md`.
- Bay platforms: trains turning back take bays, through trains do not (`bay_t1`-`bay_t9`).
- `P`/`LT` single-track sections: claims, last free track, longest waiter first, the loop claim
  (Nepřevázka), track choice keeping waypoints.
- Far-side platform whose exit crosses another platform (Čachovice, `oc*`, `ocx`): `locks_with_others`.
- Block posts (`f1`-`f11`): following trains, turners, coupling in a section.
- Held at the platform and boarding (`pa`-`pg`), held-train slots (`h1`, `h2`).
- Stepping aside and overtaking at choose signals (`s1`-`s9`, 12 overtaking scenarios), single-track
  overtaking at `LT`/`P` stations (line 062).
- Platform length choice (shortest that fits, coupling pairs).
- Keeping a track for the other direction: a double-track pair of 3-track stations with locals and
  expresses. The recovered layout of 2026-10-13 locked at once with the vehicles of today's pakset (one
  express with no route), so it is not in the set yet: find out why first.
- Autoblock aspects (`abstale`), entry signal aspects, passengers changing trains, the road ring
  deadlock warning (`rg5`), timetable first slots.
