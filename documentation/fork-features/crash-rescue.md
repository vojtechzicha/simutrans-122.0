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

## The train guard

`can_go_alte_richtung()` no longer asserts. When the route does not start under the front vehicle it does what the
function already did for broken convoys: warns (`... => fixing!`), sets `akt_speed = 8` and returns false, so
`vorfahren()` lays the train out on its route anew (`lay_out_on_route`, which moves every vehicle to the route's
first tile, giving up the reservation of the tile it left; `drive_to` already gave up the tiles between the
wagons). It also posts a message under Problems, at the train:
"NAME did not stand where its route starts and was set on it anew (STEP)."

STEP says which part of `drive_to()` first left the route off the train, checked after each of them:
`route search` (the route as found), `avoid_throat_turn`, `plan_layover`, `pass_standing_partner`; `unknown` if
none did (then the train moved after them). If the message shows up in the game, the step and the place are where
to look for the cause.

## The rescue save

While the world runs interactively (`arm_rescue` around `welt->interactive()` in `simmain.cc`), a SIGABRT (a failed
assert, `dbg->fatal`), SIGSEGV, SIGBUS, SIGFPE or SIGILL on the main thread first saves the game in the autosave
format (zipped, level 1: about 8 s for the owner's 400 MB game, a normal bzip2 save takes about 57 s) to
`save/rescue-<pak>-<YYYYMMDD-HHMMSS>.sve`, then the game ends as before (the signal is raised again with the
default handler, so macOS still writes its crash report). `rescue.txt` in the user dir names the file; the next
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

A rescue save holds the game as it was at the error, the cause included. With the guard above, a train like the one
of 4 Dec is set right when it next starts.

Loading one from the command line needs the full name (`-load rescue-pak128.cs-...sve`): with a dot in the name and
no `.sve`, `-load` does not find it and the game makes a new world.

## Tested

- `tests/scenarios/route_off_front.txt`: the harness command `offroute NAME` (`convoi_t::test_route_off_front`)
  makes the train's next route start a tile ahead of it, as a step of `drive_to()` might. Three times, on the way to
  a through stop (a train reversing at an end leaves the function before the check): the train keeps running and
  three messages say "(test)" (`expect_messages`). With the old assert put back the scenario stops with the owner's
  "Assertion failed: (pos == route.front())".
- The rescue on the owner's 15:49 save, interactive with `SDL_VIDEODRIVER=dummy`: `kill -ABRT` wrote
  `save/rescue-pak128.cs-20261204-204542.sve` and `rescue.txt`, the process ended with 134; the rescue save loads
  and runs on; a batch run left `rescue.txt`, an interactive start showed the note and removed it.
