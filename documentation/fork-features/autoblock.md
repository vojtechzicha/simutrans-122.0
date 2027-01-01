# Autoblock signals (fork feature, no save change)

Signal flag `AUTOBLOCK` (makeobj `is_autoblock=1` with `is_signal=1`, 8 or 16 images like a plain
signal, or 12/24 with yellow: red, green, yellow N,S,W,E, then the same for catenary); the owner's `VZ-Signals-D1-{New,Old,Dwarf}-Block` become autoblocks (new plain
`-Main` objects take their old art). Display only: it drives, reserves and makes the track one-way
exactly like a stock signal (`is_simple_signal` stays true), since trains stop when `block_reserver`
fails, never on a signal's state; the tool places it one-way only (like `P`). Aspect
(`signal_t::refresh_autoblock`, obj/signal.cc): red while a tile of its block, from the signal in
the direction it applies to up to and including the next signal or station boundary that applies
(every switch branch except legs against a one-way signal, at most 256 tiles), is reserved by
another train than the one holding the signal's own tile (so a train standing in a siding of the
block keeps it red until one passes), and red once the head of that train is past it
(`head_is_past`: it holds the tile, which is not on its route from the head to its reservation end);
before that it is never red for others once that train has reserved on into the block. Otherwise
(`get_block_aspect`) yellow when the signal or `LT` at the end of the block is red (its state, any
kind of signal; a plain signal is red until a train reserves past it, an `LT` without aspect images
always) or the block ends at a buffer stop, green when it is not red (green or yellow); at a switch
every branch counts, except that the way the train holding the signal reserved is followed alone
(tiles reserved by it), so it sees its own next signal. An object without yellow images shows green
instead. `get_autoblock_aspect` computes it, `refresh_autoblock` sets it. The train passing it sees
the same (`is_signal_clear` and the `signs` loop of `block_reserver` call `refresh_autoblock` instead
of setting green). Event-driven, nothing per step: any rail signal or `LT` turning red or no longer
red walks back to the autoblocks whose block ends there (`roadsign_t::set_state` calls
`refresh_autoblocks_ending_here`; green to yellow is not passed on, and an autoblock is red only by
its own block, so it goes back one signal); the head of a train entering the tile after an
autoblock refreshes it (`rail_vehicle_t::enter_tile`, `refresh_autoblock( false )`: the ones behind
are red anyway, the train still holds that tile); the last vehicle leaving an autoblock refreshes it
and leaving any signal or `LT` walks back to the autoblocks whose block ends there unless its aspect
change just did (`refresh_autoblocks_behind`, `rail_vehicle_t::leave_tile`); `block_reserver` sets
the signals and `LT`s whose reservation it frees once the whole way is freed
(`refresh_freed_signals`: autoblocks refreshed, others red) and, after reserving over a switch,
refreshes the autoblocks on its other branches; a train entering a depot or deleted
(`refresh_autoblocks_around` from its front and rear tiles); placing, turning or removing any signal
or sign (the autoblocks behind it, `refresh_autoblocks_ending_at` in simtool.cc; the walk back never
passes a one-way signal against its direction and follows each branch up to 256 tiles); after
loading, `refresh_loaded_autoblocks` once the convoys reserved their routes again (`finish_rd` lists
them). `roadsign_t::any_autoblock` (also as `signal_t::any_autoblock`) keeps all of it off until one
exists. Stale until the next train: coupling, a train leaving a depot inside a block, reservations
made by `reserve_route`, building or removing a switch. A stock exe reads them as plain signals.
Tested headless (harness `abstale on` compares every autoblock with `get_autoblock_aspect` each
step): chains, following trains, a branch joining, sidings, depot, deletion, save/load; driving
identical to plain signals, 0 stale aspects in 187000 changes; with 112 autoblocks and 15 trains on
one line about 1% slower than the layout-only rule, plain signals with autoblocks on the map within
noise.

## Green before a main signal (1 January 2027)

The owner: "the autoblock now never shows green on an autoblock before a main signal ... if trains comes closer it should have a
potential to show green - by asking about that signal". A train asks a signal only four tiles before it, when it is long past the last
autoblock, so that autoblock saw the main signal red and was always yellow. Now a train let past an autoblock (with yellow images;
four tiles before it, `rail_vehicle_t::can_enter_tile`) asks the signal at the end of its block at once
(`ask_signal_after_autoblock`). Clear: the way behind the main signal is reserved as if the train stood there, the main signal shows its
own aspect, and that turns the autoblock green; so green is a promise, no guess. Not clear: the autoblock stays yellow, the main signal
red, and the train asks again in front of it as ever. Without a train near, yellow as before. This is the one thing about autoblocks that
is not display only: the way into the station is taken one block earlier.

- Asked early (`get_signal_asked_early`): plain, choose and pre-signals. Not platform signals, `LT` and block posts (their checks
  count on the train standing there, and an `LT` shows the claim already), not long block and priority signals (they may reserve without
  letting the train past), not a signal on a level crossing; nor for a train in a single-track section or with a claim.
- No route search so far ahead: `convoi_t::is_waiting` is false during the call (`asks_ahead`), also for a train that starts from a red
  autoblock. So a choose signal clears early only for the planned platform; if that is taken the autoblock is yellow and the
  train chooses another at the signal as before.
- A level crossing between the autoblock and the main signal is still asked when the train gets there; behind it
  `get_stop_after_crossing` finds the next stop from the reservations, without asking the main signal a second time.
- Asked once per autoblock, no list and nothing per step. No save change (the reservation and the next stop were saved already).
- The owner's map has about 480 autoblocks that end at a main signal, some 400 of them at a choose signal, and a third have a level crossing between.
- Test: scenario `autoblock_green` (`watchpassed`, `expect_passed`).
