# Platforms (fork feature, savegame 122.18)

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
  lines with convoys; a loading entry, with the next stop after any further stands or tracks of the same stop: a bus boarding on two bays of one stop shows at both, an All off arrival stand only as arrival. Since
  2026-12-29 a stand whose line stops next at an All off or Terminal stand of the same stop is a group of its own with this
  stop as next stop and destination, always named, and no arrival: Praha, Kobylisy, 162/169 at L, then All off at D: "162
  169 > Kobylisy", the arrival is at D; it stays an arrival when the last stand is the same platform (Český Těšín) or a
  layover tile (Ostrava, Hrabůvka, Poliklinika). Before, it showed the next trip's destination; 8 entries at 4 stops.
  With destinations the card says it twice
  ("162 169 Kobylisy > Kobylisy"), without once: so the owner wants it. The departure boards list nothing there), grouped by the next stop where
  passengers may get off, with the departure board's line number and destination
  (`gui_departure_board_view_t::get_departure_texts`), arrivals ("arr.": lines that only let people off there, and since
  2026-11-29 every line whose trip ends there, also where it boards again: `trip_ends_at`, the departure from the stop
  before goes to this stop as the boards reckon destinations; tram 19 at Praha, Pankrác; 1,759 of 50,866 platforms on
  the owner's save gained arrivals, termini mostly; a card shows them only when a cell is left; an arrival carries the
  line number in force on the way in, i.e. a board text from the entry before: one set at the arrival entry is for the
  trips leaving from there, Praha, Skalka: 100111/329 sets 111 at stand B, where the 329 from Škvorec ends), rule 4 (a group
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
  the compact form; stands default to next stop, `PLATFORMS_STANDS_DEST` adds destinations. Without them a stand's card
  still gives the destination of a line whose trip starts there (`platform_member_t::starts`, `trip_starts_at`: back
  from the boarding entry past this stop's other stands and tracks and past stops where passengers only get off, the
  departure from the stop before goes to this stop, or that stop is All off and the bus comes empty; owner's request
  2026-12-02, Praha, Divoká Šárka: "108 Dejvická ↘ Nádraží Ruzyně", the bus comes in at an All off stand, 59 and 191
  run through and keep the next stop only; the All off case from his report the same day, Praha, Michelangelova: the
  138M ends at Skalka, runs on empty and turns there, now "138 Ústavy Akademie věd 101 111 125 329 ↖ Skalka"; up to 139
  departures on the map gain it), first in the
  group and not when it is the stop the card names already (`get_runs`, `starts_only`). A cell with two destinations or
  more wider than 300 px (at LINESPACE 11) turns every such cell of the card into a small table (`wrap_cells`, drawing only:
  `get_card_text` keeps the order): the arrow and the stop it names on top, then a row per run (owner's report
  2026-12-12, Beroun, autobusové nádraží: six lines starting at a stand made one row the width of the screen). A tab on top of each card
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
  the display a row per platform of its tile (number, time, line (`Ex1/R62`: the numbers in turn every other 3 s, see
  departure-board.md), destination or vias in turn every 3 s, the delay
  when late; `get_next_platform_departure`, cached a minute for 64 stops, rebuilt when the stop's platforms change, at most 4 rebuilds per 250 ms), the sign its number and three lines.
  Which departure a platform shows (the display and the platform window): a train confirmed for it (standing there or
  its route reserved into it) first, else the first row in the board's order (the timetable on the train board).
  Before 2026-12-13 it was always the board's order, so at Praha-Libeň R 887, standing at track 1 held for a passing
  RJ, had its display show the S61 due 8 minutes before it, still on its way and 11 minutes late. Scenario
  `platforms_display_standing` (harness `expect_display X Y D TEXT`; fails with the old order).
  Placeholder art: `steam-fork.sh platforms` builds `fork-platform-objects.pak` into the pakset folder. Seen at
  Hranice (owner's save) and on the test layout with the placeholder pak as an add-on (`-addons`, harness
  `platformsign NAME X Y DIRS [ctrl]`).
- Export: stops `platform_flags`, `platforms`; schedule entries `platform`; convoys `platform`, `platform_state`.
- Tests: `platforms_basic`, `platforms_changed` (harness `platforms`, `expect_platform`, `expect_lines`,
  `expect_platform_state`, `platformnumber`, `cardview`, `platformsign`). Seen on the owner's save through the harness screenshots:
  cards at Hranice (station, bus station, streets), the tab, the platform window, both boards.
