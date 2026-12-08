# Crash rescue (fork feature, no save change)

## Why

On 4 Dec 2026 the owner's game (Mac app) stopped 13 minutes into a session on
`assert(pos == route.front())` in `convoi_t::can_go_alte_richtung()`: a train starting from a stop whose new route
did not begin under its front vehicle. The fork's builds keep asserts on (`DEBUG = 0` in `config.default` still
defines `DEBUG`, so the Makefile adds no `-DNDEBUG`), and an assert ends the game with `abort()`. The session had
no autosave yet (autosave runs once a game month, which is hours of play with `minutes_per_month = 480`), and a
crash writes no save on quit, so the next start loaded the 15:49 `temp-load.sve` again and the 13 minutes were lost.

The crash did not come back on a copy of that save (a whole game day headless, the coupling scenarios in all four
headings): the trigger was something done in that session. The cause is still open.

## The cause: a route search overwritten by another (found 8 Dec 2026)

On 8 Dec 2026 the guard below, which then laid the train out on its route, moved Os 19422 (Os074 [S23]) from Lobkovice
to the road at the bus stop Praha, Letiště, about 30 km away: its new route to Jiřice started at 2295,2001, a road
tile with no track within 6 tiles (`route-fixes.txt`: step `route search`). It stood there with no route.

All route searches share one set of nodes, one queue and one tile marker (`route_t::nodes`, the static
`binary_heap_tpl` and `marker_t::instance`). A search called `INT_CHECK` during its loop and after it, before it
builds the route from the nodes' parent links; `interrupt_check()` then ran `karte_t::sync_step()` when a frame was
due, and vehicles search there as well (choose signs, platform signals, the fork's overtaking, bay and layover
searches; here a bus at Praha, Letiště). The inner search wrote its nodes over the outer one's, and the outer one
followed the parent links into them, back to the inner search's start (`nodes[0]`). The stock check (`GET_NODE`) is
only in `DEBUG` builds; the fork's builds (`DEBUG = 0`) had none. The 4 Dec assert was very likely the same.

- `route_t::GET_NODE`/`RELEASE_NODE` count in every build; `route_t::is_searching()` says a search has the nodes.
- `interrupt_check()` returns at once while `is_searching()`: no frame and no `sync_step` inside a search.
- A search that starts while another has the nodes is counted (`route_t::nested_searches`, `dbg->error`); the outer
  one then gives no route (the convoy waits as with no route) instead of one built from foreign nodes.
- Cost: a long search now holds the frame until it ends instead of letting frames run between its parts.

## The train guard

`drive_to()` checks the route before `vorfahren()` (its only caller) lays the train on it. When the route does not
start under the front vehicle, it does not lay the train out on it (that moved the train to the route's first tile,
wherever that was). It writes a line to `route-fixes.txt`, posts "NAME: its new route did not start where it stands,
searched again (STEP)." under Problems, and runs `drive_to()` once more. If that route is off too, the train stays
where it is in the no-route state ("..., waits for another (STEP).") and tries again after 25 s.

STEP says which part of `drive_to()` first left the route off the train, checked after each of them:
`route search` (the route as found), `avoid_throat_turn`, `plan_layover`, `pass_standing_partner`; `test` for the
harness. The app writes no log, and the message can be filtered away, so each one also adds a line to
`route-fixes.txt` in the user dir (time, calendar minute, train and id, front tile, the route's first two tiles,
line, step). If that file appears, it is where to start looking.

`can_go_alte_richtung()` no longer asserts (stock: `assert(pos == route.front())`); its own check is now a last
resort that lays the train out as for broken convoys ("NAME did not stand where its route starts and was set on it
anew (unknown).").

## The rescue save

While the world runs interactively (`arm_rescue` around `welt->interactive()` in `simmain.cc`), a SIGABRT (a failed
assert, `dbg->fatal`), SIGSEGV, SIGBUS, SIGFPE or SIGILL on the main thread first saves the game in the autosave
format (zipped, level 1: about 8 s for the owner's 400 MB game, a normal bzip2 save takes about 57 s) to
`save/rescue-<pak>-<YYYYMMDD-HHMMSS>.sve` in the user dir (a path from `env_t::user_dir`: the current dir need not
be it), then the game ends as before (the signal is raised again with the default handler, so macOS still writes its
crash report). `rescue.txt` in the user dir names the file, written only when the save is there; the next
interactive start shows "The game stopped on an error last time. It was saved just before as ...: load it from the
load dialog." and removes `rescue.txt` (batch modes leave it).

Rules, because the world may be broken at that moment:

- a new file only: never loaded at start (the start rules of `temp-load.sve` in `mac-play.md` are unchanged),
  nothing overwritten; `karte_t::save` writes `NAME.sve_` and renames it when done, so a save that fails half way
  leaves no broken `.sve`;
- once: the handler resets itself first, so an error during the rescue ends the game at once; on Mac/Linux an
  alarm (180 s) ends a rescue that hangs;
- not from another thread (a sound or display thread's crash ends the game as before), not in network games, not
  in batch modes (`-forktest`, `-export`, ...; they never arm it).

A rescue save holds the game as it was at the error, the cause included.

Loading one from the command line needs the full name (`-load rescue-pak128.cs-...sve`): with a dot in the name and
no `.sve`, `-load` does not find it and the game makes a new world.

## Tested

- `tests/scenarios/route_off_front.txt`: the harness command `offroute NAME` (`convoi_t::test_route_off_front`)
  makes the train's next route start a tile ahead of it, as a step of `drive_to()` might. Three times, with a second
  train on the line: `drive_to()` searches again each time (three "searched again (test)", no "set on it anew"), both
  keep running, nothing stands still (no reservation left behind), `route-fixes.txt` has three lines.
- The cause depends on timing (a frame due during a search), so no scenario shows it (batch modes run no
  `interactive()`); see "Tested on the owner's game" below.
- The rescue on the owner's 15:49 save, interactive with `SDL_VIDEODRIVER=dummy`, both with `-singleuser` and as
  the app has it (user dir apart from the game's folder: `HOME` in a scratch folder, no `-singleuser`): `kill -ABRT`
  wrote `save/rescue-pak128.cs-<time>.sve` and `rescue.txt` in the user dir, the process ended with 134; the rescue
  save loads and runs on; a batch run left `rescue.txt`, an interactive start showed the note and removed it.
- Not tested: a real assert in the release app (only the signal from outside, on the test build), and the Windows
  build (`signal()` for SIGSEGV catches access violations in the MinGW runtime, no SIGBUS or alarm there).

## Tested on the owner's game (8 Dec 2026)

- The quit autosave of that session: Os 19422 stands at 2295,2001 (road, Praha, Letiště) in the no-route state.
- The 13:59 `temp-load.sve` export: no track within 6 tiles of 2295,2001, so no rail search could reach that tile.
- The nested search itself is not reproduced (it needs a frame due inside a search and a vehicle searching in that
  frame; the owner met it about once an hour). Its precondition was measured on a copy of the quit autosave, run
  interactive (`SDL_VIDEODRIVER=dummy`) for 10 minutes with a throwaway probe: without the guard in
  `interrupt_check()` 174 of 17,408 frames ran inside a route search; with it, 0. No nested search in either run.
- Longest single search in that save: about 140 ms, a bus with no route (PID 481 Uhlířské Janovice – Čáslav)
  retrying every 25 s. With the guard the frame waits for it, so expect a short hitch there.
- `tests/run.sh`: 40 of 40.
