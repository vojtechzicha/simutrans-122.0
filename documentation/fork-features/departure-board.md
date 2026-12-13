# Departure board (fork feature, savegames 122.13, 122.14 and 122.26)

The stop window's departure tab (`gui/departure_board.*`, `gui_departure_board_view_t`) has a board per
kind: passenger trains (rail, monorail, maglev, narrow gauge), other passenger vehicles (bus, tram, ship, air, and
rail set to the city board: a metro) and freight (the stock board, `gui_departure_board_t` in `halt_info.cc`, now freight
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
  leave a stop without a timetable); until then estimated (`simline_t::estimate_run_times`, also the JSON export's `run_time`: the distance over the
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
- Two line numbers in turn (2026-12-06, no save change): a train that is two lines at once on part of its way (the
  Ex1 trains are also ODIS R62 between Ostrava-Svinov and Návsí; S70/P2 around Hořovice) gets the line text
  `Ex1/R62` from the stop where that starts, and Auto (or its own number) where it ends. Real SŽ boards show only
  Ex1; the owner wanted both. A `/` splits only when every part begins with a letter (`Ex1/1`, `100242/243` stay
  whole), at most 4 parts (`board_names_t::split_line_number`). The badge shows the parts in turn every 3 s on one
  clock with the platform displays' destination and vias (`get_line_part_now`, `LINE_TURN_MS`), as wide as the
  widest part with the text centred (`get_line_text_width`), so nothing else on the row moves: both boards, the
  convoy window sign and the hover sign (`draw_line_badge`), the platform window. A row that already alternates
  (a coupled pair's 1/2, 2/2; the display's destination and vias) changes the number every other turn, so each
  train shows each number. The cards and track signs do not switch: a member, so a chip, per part
  (`split_member` in `simplatform.cc`), which the export lists too. The string stays one text everywhere else
  (schedule list `{line Ex1/R62}`, export `board.line`); the Line number label's tooltip says how. Name headers
  with a comma (`[S31,S36]`) are not split: all 14 such lines of the owner's game set board texts at their stops,
  so the header never reaches a board. Scenario `platforms_switch_number` (the chips); the switching itself was
  seen on a copy of the owner's save through throwaway harness screenshots: Karviná hl.n. (Ex1 and R62 in turn on
  the Ostravan and Kysučan rows, S2 and S4 unchanged), Ostrava-Svinov (EC 145 to Čadca switches, the Ostravan to
  Praha shows Ex1), Hořovice (the existing S70/P2 of Os170 switches; cards show P2 and S70 chips), the convoy
  window of R 340 Kysučan.
- JSON export (2026-12-08): each schedule entry's board texts (`get_stream_texts`: number, category, destination and
  vias as `fill_stream_texts` makes them, which now calls it; `is_departure_entry`: the test `add_line_streams` and
  `add_convoy_stream` use) and every stop's boards as they stand (`get_row_count`, `get_row`, `get_alt_row`,
  `get_row_texts` on a board built per stop and kind). The save viewer draws boards in this look from them.
- City board (savegame 122.26, 2026-12-13): the owner's Prague metro ([A], [B], [C]) is rail, so every stop listed it
  on the train board among the R and Ex trains, five rows of C at Praha hl.n., the convoy id as train number ("6075")
  and the railway half of the stop names ("via Florenc, Praha-Bubny, Praha-Holešovice" for Vltavská and Nádraží
  Holešovice, "Praha-Kačerov" for Kačerov), tracks 1-4 at metro-only Můstek. A rail schedule can be set to the
  city board (`schedule_t::city_board`, schedule flags bit 8, text form too; the schedule window's Board tab, "City
  board", shown for rail only): `gui_departure_board_view_t::is_train_schedule` is false for it, so `get_kind` puts it
  on the other board, and every place that chose the train look by waytype asks that instead: stop names and vias
  (`get_departure_texts`, `get_stream_texts`, `get_auto_texts`), the destination sign (`convoy_sign_t`: amber look, no
  train number; it reads the line's setting, as `get_kind`, and its cache keys on it), the platform cards' chips and
  next-stop names (`platforms_t::add_lines`) and a group's heading when only such lines use it (the platform window's
  title and the card's tab keep the track's name: a metro track of Praha hl.n. is still "Praha hl.n."). Its badge has one neutral metro colour for every line (`get_badge_waytype` gives
  `ignore_wt`, `badge_color` 0x5A6478). The other board's platform column says Track instead of Stand when every row
  with a number is rail (`platforms_are_tracks`), and the stop window's other tab is "City transport" instead of
  "Buses & trams" where such a line stops (`halt_info_t::update_board_tabs`, bit 7 of `board_kinds`). Only boards
  and signs change: the metro still drives, signals and boards as rail. A flag-only edit keeps learned running
  times, anchors and delays (`same_except_board` sees the same entries). Saved for an older version the flag is
  dropped. Export `schedule.city_board`; the line's `board_kind` follows; the save viewer's board says Track for a
  column of rail lines only. Scenarios `city_board` (boards, sign, save)
  and `city_board_gui` (the checkbox, applied when the window closes); harness `cityboard NAME 0|1`, `linename`,
  `expect_board X Y KIND has|lacks|show TEXT`. On a copy of the owner's autosave of 12 Dec with the four metro lines
  set: Praha hl.n. trains board without C, its City transport tab "C Háje via Kačerov, Opatov", "C Letňany via
  Florenc, Kobylisy"; Můstek only the city board (A, B, Track column); Kačerov's train board S8/S88 only; kept
  through save and load. Ticked in the window on [B] alone (36 trains): Můstek lists B on the city board, A stays on
  the train board; 30 game minutes on, nothing stuck but R 887 coupled at Praha hl.n., stuck the same without it.
- Drawn by hand: a blue train board (time, train, line badge, destination with vias below, delay) and a
  dark amber board for the others (coloured line badge, destination and vias, "5 min" up to an hour,
  delay; listed by when they leave, the train board by the timetable). Rebuilt once a calendar minute (or when lines or convoys come or go); clicking a row opens
  its train. Without the calendar times are `tick_to_string` and nothing is timetabled.
Tested on a copy of the owner's game (Brno hl.n., Praha hl.n., Staré Město, Ostrava-Svinov, Zábřeh,
Brno Mendlovo nám.) with a throwaway hook that opens the windows and dumps the rows.
