# Live viewer: the save viewer served by the running game, live departure boards

The save viewer (`tools/saveviewer`, see `save-tools.md`) can be opened from the running game itself, at
**http://localhost:13390/**. It then shows the game as it is now, with no `-export` and no file:

- **The whole viewer** (dashboard, diagnostics, lines, timetables, stops, maps). It is built from a *snapshot*, the same
  JSON that `-export` writes. The game builds it in slices while it runs on. The top bar shows the game's clock (live),
  how old the snapshot is, and **Refresh** for a new one.
- **Live:** the clock, the trains on every map (position, state, delay, load; every 2 s), and the stops' departure
  boards (Overview and Departures, "Live boards (the game now)"; every 2 s).
- **Full-screen board**, `#board/ID` (the button on a stop's page; `#board` chooses a stop by name). It shows the stop's
  train board and bus/tram/boat board, large, with the clock, for a second screen or a tablet. It needs no snapshot,
  so it opens at once. Line numbers like `Ex1/R62` switch every 3 s as in the game, as wide as the widest part.

Opened from a file, the viewer is as before; `#board/ID` then shows the boards as saved.

**In the game:** the stop window's Departure board tab has an **In browser** button, right of the Trains / Buses &
trams tabs (hidden on the freight board). It opens that stop's full-screen board in the default browser
(`dr_open_url` in `sys/simsys.cc`: `open` on macOS, `ShellExecuteW` on Windows, `xdg-open` elsewhere). It is greyed when
the live viewer is off: `live_viewer_port = 0`, a network game, or another game has the port. The label is short
because a stock roundbox button cuts text that is wider than the default button width. The harness's
`framesnap halt:ID FILE` screenshots a stop window on that tab (`halt_info_t::show_departure_board`).

## Settings (`simuconf.tab`, the user's or the program's)

- `live_viewer_port = 13390`: the port; `0` turns the viewer off. If the port is taken (a second game), that game has
  none; the log says so.
- `live_viewer_lan = 0`: `1` also answers other computers of the network, e.g. a tablet as a board at
  `http://MAC-NAME.local:13390/#board/ID`. macOS and Windows then ask once whether the game may accept connections.

There is no in-game switch: nothing changes unless a browser asks.

## How it works (`network/live_server.*`)

- **Main thread only.** `karte_t::interactive` calls `live_server_t::poll()` once per round, after the events. It
  accepts, reads and answers on non-blocking sockets, so the game never waits for a browser. Every answer reads the
  world between two steps, like the GUI does.
- Not in network games (`env_t::networkmode`) or batch modes: `interactive` is not run there. `karte_t::destroy`
  calls `world_destroyed()`, which drops the snapshot and its job and counts a new *generation*. A page still showing
  the old game says "another game is loaded" and offers to load it.
- **Requests.** GET and HEAD only. Every request gets one answer, then the connection closes. A Host header that is not
  this computer (`localhost`, an IP address; with `live_viewer_lan` also a name with no dot, `.local` or `.lan`) gets
  403, so a web page cannot read the game through a name of its own (DNS rebinding). The server allows no other site's
  pages to read its answers (no CORS). Nothing can change the game.
- **Answers:**
  - `/`, `/viewer.css`, `/js/*.js`: the viewer.
  - `/api/info`: generation, save name, snapshot state (`none`, `building` with `progress`, `ready` with `size`,
    `minutes`, `build_ms`), and `now` (date, paused).
  - `/api/snapshot/start`: begins a new snapshot.
  - `/api/snapshot.json`: the finished one, gzip.
  - `/api/stop?id=N`: date, id, name, and `boards` exactly as the export's `stops[].boards`, so the viewer draws them
    the same way.
  - `/api/stops`: `[id, name, kinds]` for stops with a passenger board (1 trains, 2 others).
  - `/api/live[?convoys=1]`: date, paused, fast_forward, and convoys as
    `[id, x, y, z, state, schedule entry, running late, departure delay or -1, loaded, load %]`.
- **The snapshot** (`savegame_export_t::start_job`, `step_job`) is the export split into steps.
  - The large parts are written one item per call: each line, stop, convoy, label and track row. The small parts are
    written whole.
  - It works for 12 ms, then lets the game run for 12 ms. When the game is paused it works 40 ms at a time.
  - The output goes through `json_memory_sink_t` with gzip (level 1), into memory.
  - The objects are taken as handles when their part starts, and each is checked again when written. So a line, stop
    or convoy removed meanwhile is left out: the snapshot covers the 15–25 s it takes, not one moment.
  - `-export` runs the same job in one go (`json_file_sink_t`). Its output is unchanged: byte for byte against the
    earlier build, apart from the order of labels, which already differs between two runs.
- **The viewer's files are built into the program**: `network/live_viewer_files.cc`, written by
  `tools/saveviewer/embed.py`.
  - Each file is plain C string literals with octal escapes outside ASCII (no source encoding to guess), in pieces of at
    most 60,000 bytes (MSVC's limit).
  - The Makefile runs the script when a viewer file changes, if `python3` is there; otherwise (the Windows build) the
    checked-in file is used. **Run `python3 tools/saveviewer/embed.py` after changing the viewer and commit the result**;
    `--check` says whether it is up to date.
  - For work on the viewer, the environment variable `SIMUTRANS_VIEWER_DIR=/path/to/tools/saveviewer` makes the game
    serve the files from disk instead (reload the page, no build).

## Costs on the owner's game (copy of the 6 Dec 2026 save, 7192 × 5403, 2,404 lines, 13,892 stops, 4,652 convoys)

- First snapshot: about 12 s of work, spread over about 24 s while the game runs. About 70 % of it is the stops'
  platform lists (`haltestelle_t::get_platforms`), built on first use.
- A second snapshot: about 15 s.
- Result: 155 MB of JSON, 16.7 MB compressed. Fetched in 0.14 s; the browser parses it in about 1 s.
- Each round trip of a live answer takes a few ms (`api/stop` about 5 ms, `api/live` with every convoy about 4 ms,
  220 KB). `api/stops` takes about 70 ms; only the board page's chooser asks for it, once.
- Nothing is done while no browser asks, apart from one non-blocking `accept` per round.

## Tested (headless, `SDL_VIDEODRIVER=dummy`, the copy of the save loaded without `-export`)

- `curl`: Praha-Bubny's live board, the same rows as the game's board (R 1239 R24 → Rakovník on track 1, metro C,
  trams), changing as the game runs. Also checked: a foreign Host header (403), POST (405), a path outside the viewer
  (404).
- In Chrome (Playwright):
  - The board page with no snapshot.
  - The loader's progress while the snapshot is built.
  - The stop page with live boards.
  - The map, where 48 of 50 driving trains moved within 9 s.
  - 301 pages of the full viewer with no error.
  - Ostrava hl.n.'s board switching Ex1/R62.
  - The board page from a file (sample.json).
- `live_viewer_port = 0`: nothing listens. `live_viewer_port = 13391`: it listens there, on 127.0.0.1 only.
- In a real game window (not headless), the snapshot took 24.5 s, the same as headless.
- `tests/run.sh`: 40 of 40.
- Not tried: loading another game while a page is open, and the Windows build of the new files.
