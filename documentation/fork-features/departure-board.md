# Departure board (fork feature, savegames 122.13 and 122.14)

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
