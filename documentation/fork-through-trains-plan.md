# Through trains: a few trains run on past a busy line's end (fork)

Status: built on 2026-12-12 (branch `through-trains`, save 122.24); the feature file is
`documentation/fork-features/through-trains.md`. On 2026-12-12 the owner approved change points and passed stops and
asked for extra services (section 10). Asked by the owner on 2026-12-11: busy Praha - Brno and Praha - Děčín (Ústí) lines, and a
few real trains running Brno - Praha - Děčín (Ex3/4 Budapest - Hamburg, Ex3/5 Graz - Berlin in the game, both parked
with no trains). Modelled as they are, nobody changes in Praha and the through trains overflow. His wishes: passengers
decide when they board, the train's freight list shows who rides on, the busy lines do not lose their passengers; and
a through train that does not stop in Praha hl.n. (Ex3/5 skipping it) should still count as if it stopped there for the
passengers' planning. A throwaway prototype tested the ideas (section 7); it is the local branch
`proto/through-trains` (not pushed, not for `main`).

## 1. Why it overflows

- `haltestelle_t::rebuild_connections` gives every stop a schedule reaches one edge of weight `WEIGHT_WAIT` + 1 per stop
  on the way. How often the line runs plays no part.
- So Brno -> Ústí on Ex3/5 (8 + 4: Česká Třebová, Pardubice, Praha, Ústí) always beats Brno -> Praha -> Ústí on the
  busy lines (8 + 3 + 8 + 1): every passenger
  crossing Praha from any stop of the through train plans on it, and waits for it, since `fetch_goods` loads only a
  packet whose next stop (`zwischenziel`) is one the train stops at.
- Measured (section 7, a through train every 4 hours beside two lines every 20 minutes): 1,100 passengers waiting at
  the ends on average against 48 without the through train, and the busy lines carry half of what they did.

## 2. The rule

1. **Planning stops at the change point.** On a through train's schedule, a stop marked as the change point (Praha
   hl.n.) cuts the planner's walk: the train gives edges up to it and from it on, none across it. The planner sees two
   ordinary trains, Brno - Praha and Praha - Ústí, as if the through train ended in Praha. The busy lines keep the
   passengers they have today.
2. **Passengers decide when they board.** Every passenger waiting at the stop has a planned next change V (from the
   planner, e.g. Praha hl.n. or Praha-Libeň), whether or not this train stops at V. When the train loads, the game
   looks up their next leg after V (the same search the halt at V would do). If this train stops there after the
   change point, they may board and stay aboard: their next stop becomes that stop, and the freight list shows them
   "> Děčín" from Brno on. Otherwise only those whose V is a stop of this train board, for V as usual.
3. **Fair share: the first train still wins.** A through passenger keeps their planned change (`planned_via`). While
   the through train still stands at the stop, a train that leaves first for that change takes them over, as the fork
   already does for every passenger (`take_boarded_passengers`), and they ride as planned. So only those who board in
   the last minutes before the through train leaves, after the busy train before it has gone, ride through, which is
   what real passengers do.
4. **Through, not counted as changing.** They do not get off in Praha: no transfer in the stop's statistics, no seat
   lottery at the platform, revenue per hop as usual.

Without rule 3 the prototype's through train, standing at Brno until its slot, collected every through passenger for
hours while busy trains left past it: 46% of the Brno - Děčín passengers boarded it and 43% rode it all the way (its
fair share is about 5%), and the busy lines lost 24%. With it 5% ride through and the busy lines lose 2 to 7% (the
passengers the through train really carries).

## 3. Which passengers: any planned change, not only Praha hl.n.

The owner's game (FORK-CZR-VZ.sve of 11 Dec): at Pardubice the passengers for the north plan their change at
**Praha-Libeň**, from Kolín at Mladá Boleslav; Praha hl.n. is only one of the places they change. So rule 2 looks one
change ahead from whatever change V the passenger planned, also a stop this train does not call at, not only from the
marked stop. The marked stop says where the planner stops seeing the train, nothing more. Chained change points (two
through sections in a row) follow one after another.

This means a second pass over the stop's waiting passengers in `fetch_goods` (the stock pass only looks at those
whose next stop is one of the train's), with the look-ahead for each different (V, destination). Tested with a
fourth station (section 7, `thr_liben`): the north line starts at Libeň, which the through train does not stop at,
so everybody plans the change there. Looking only at the train's own stops, nobody rode through; with the second pass
540 did, the busy lines lost about 5%, nobody was left waiting.

The same snapshot also shows the limit: with Ex3/4 and Ex3/5 as they are now (north of Praha only Ústí hl.n.), nobody
waiting at Wien, Břeclav, Brno, Česká Třebová, Pardubice or Kolín would ride through at that moment. Their next leg
after Praha goes to Mladá Boleslav, Neratovice, Milovice, the airport or within Praha, none to Ústí. On these lines
the through trains would mostly carry passengers to and from Praha, and with this rule they can never take anybody's
passengers away.

## 4. A through train that does not stop at the change point (Ex3/5 past Praha hl.n.)

The train runs Pardubice - Ústí without stopping in Praha (e.g. through Praha-Libeň and Holešovice), but passengers plan
it as two trains changing at Praha hl.n.

- The schedule names Praha hl.n. as a **passed** stop: the planner cuts there as in rule 1, the train never drives
  there, unloads or loads there. Passengers whose planned change is Praha hl.n. (or any other, section 3) and whose
  next leg after it is a stop of this train beyond Praha board and ride through; those who only go to Praha (or change
  there to somewhere it does not go) never board it.
- How it is entered, two choices:
  - **(A, recommended) an entry of its own**, stop type "Passes" (the schedule dialog's badge cycle gets one more
    type): the owner clicks Praha hl.n. on the map as for any stop, the list shows it in place as "Praha hl.n.
    (passes)". The convoy skips it when choosing where to drive. The cost: every place that walks the schedule for the
    next stop (driving, coupling, `P`/`LT` and passing-train look-aheads, boards, platforms, slots; about 40 places)
    must skip it like a waypoint, and that is where the risk is.
  - **(B) a setting of the stop before**, "then passes Praha hl.n." (what the prototype does): nothing that drives
    the train changes, but it is harder to see and edit, shown as a second line under Pardubice.
- The boards of Praha hl.n. do not list a passing train; its destination signs and the boards elsewhere show the
  whole trip (to Berlin), with no Terminal workaround.

## 5. In the game

- Schedule dialog: a "Change point for planning" checkbox per stop entry (Scheduling tab), badge on the entry row, and
  the "Passes" stop type of 4A. Only lines that need it get it; nothing else changes.
- Train window: through riders show their real next stop ("> Děčín via Děčín"); the stop window of Brno still lists
  them "via Praha hl.n." while they wait (they have not chosen yet). (Planned: "(through)" after it; not built.)
- Stop window of Praha hl.n.: a line that passes it is not listed (planned: listed as passing; not built).
- Export and viewer: the entry flag, the Passes type and `planned_via` per packet (keys added, old ones stay).

## 6. Code and save

- `schedule_entry_t`: a planning cut flag and the Passes stop type (or 4B's passed halt). `rebuild_connections` cuts
  the walk there (the prototype: three lines).
- `collect_destination_halts` also returns the cuts (the halt and from which stop on the train counts as "beyond");
  `hat_gehalten`, the held-at-platform boarding (`load_while_held`) and the hand-over target pass them to
  `load_cargo` / `fetch_goods`. `haltestelle_t::find_ride_through` does the look-ahead; `fetch_goods` gets the
  second pass of section 3 (only for a train with a cut, so every other train loads as before).
- `ware_t::planned_via`: a halt handle in the two bytes of padding the packet has (stays 16 bytes); saved, part of
  `same_destination`; `take_boarded` matches it and turns the passenger back into one for that change. In
  `take_boarded_passengers` a train that does not stop at a through rider's planned change (a passed stop) is compared
  by the estimate as if it did; the prototype limits that to through riders' changes, so other passengers are handed
  over as today. Still to do: a passenger handed over into a through train decides again (the prototype keeps them
  for their change).
- Speed: on the owner's save one scan of a stop's waiting passengers cost 0.3 to 5 ms (one resumable search per
  passenger group, at Wien 83 of them). `fetch_goods` runs for every vehicle and for seats, standing and overcrowded
  places in turn, so without a cache a long train would repeat it some 30 times: the real one caches the next leg
  per (change, destination) until the next reroute.
- Save format 122.24 (entry flag, Passes, `planned_via`). `-saveversion` to older versions: a cut stop becomes a plain
  stop (the old overflow), so the downgrade should rather make it Terminal; a Passes entry is dropped.

## 7. Tests (prototype, headless)

Scenarios `thr_*` on the branch (`tests/gen.py` writes them): Brno - Praha - Děčín 50 tiles each, a busy line each
way every 20 minutes (200 seats), a through train every 240 minutes, 60 passengers every 20 minutes for each of
Brno-Praha, Brno-Děčín and Praha-Děčín both ways, 24 hours. Average waiting passengers (sampled every 5 minutes);
"rode through" counts the whole 24 hours, "busy carried" the convoys' last two game months (about 16 hours).

| Variant | Waiting at ends for the other end | Waiting at Praha | Rode through | Busy S / N carried |
|---|---|---|---|---|
| No through train | 48 | 110 | - | 11,580 / 11,640 |
| Through train as today (naive) | 1,085 | 48 | - | 5,820 / 5,820 |
| Terminal at Praha (works today, no code) | 27 | 103 | 0 (all off, some back on) | 11,145 / 10,875 |
| Change point, no hand-over | 27 | 82 | 3,675 | 8,800 / 8,665 |
| **Change point with hand-over** | 27 | 103 | 420 | 11,145 / 10,875 |
| Passes Praha, as today | 1,031 | 48 | - | 5,820 / 5,820 |
| **Passes Praha with the rule** | 25 | 105 | 420 | 11,325 / 11,400 |

`thr_liben`: the same, with the busy north line starting at a fourth station Libeň before Praha, which the through
train does not stop at (it stops at an extra station between Brno and Praha), and no Praha - Děčín demand. Everybody
plans the change at Libeň.

| Variant | Waiting at ends | Rode through | Busy S / N carried |
|---|---|---|---|
| Looking only at the train's own stops | 129 | 0 | 11,400 / 5,850 |
| **Any planned change (section 3)** | 99 | 540 | 10,815 / 5,475 |

On the owner's save: the eligibility check of section 3 and its cost. The 45 scenarios pass with the prototype, but
none of them checks passengers (the passenger scenarios are still on the README's "to rebuild" list), so that only
shows that trains still drive as before. Not tested: a through train running in the real game, save/load, coupling
portions, the GUI.

## 8. Other ideas looked at

- Terminal at the change point (works today): same flows as the rule in the test, but everyone gets off and competes
  with the waiting crowd for the seats again, boards and signs show Praha as the destination, Praha counts them as
  transfers.
- Frequency-aware planning (waiting time from the timetables in the edge weights): the general fix, but it reroutes
  all 2,400 lines, mixes units in the 16-bit weights and still sends every passenger to one choice. Not now.
- A train that continues as another line in some slots (Ex3 becomes Ex5 in Praha): realistic and no third line, but
  needs rules for which slots continue and the trains' way back; it would reuse rules 2 and 3. Later, if wanted.

## 9. Questions, and what was built (2026-12-12)

1. Passes as an entry of its own (4A) or as a setting of the stop before (4B)?
2. Should a through rider who boarded stay aboard even when, at Praha, a busy train would get them home sooner by
   changing? (Proposed: yes, they chose when boarding; only the boarding stop hands them over.)
3. The change point by hand per entry (proposed), or one line setting "extra train: plan nothing past its own stops"
   that cuts after every stop?
4. "As if it stopped there" is read here as passenger planning only. Should a passed stop also get a time (a
   timetable slot, a row on its board as "passes"), or stay invisible there?

Built with the proposals, as the owner did not choose: 1. stored with the stop before (4B, no driving code changes),
but shown in the window as a row of its own and made by selecting a stop and pressing "Pass this stop"; 2. yes, a
rider stays aboard; 3. by hand per entry; 4. planning only, invisible on boards. A passenger handed over into a through
train (take_boarded_passengers) does not decide again: they ride to their planned change.

## 10. Extra services (asked 2026-12-12, built)

The owner, for coaches: an "extra" service that passengers are not scheduled to use, but when it stops, all waiting
passengers reschedule if they want to use it.

- Planning: the schedule flag makes the planner skip the schedule entirely (not "a change point after every stop",
  which would still plan each hop).
- "If they want": per destination, the planner's weight of the plan from here against riding the service to each
  later stop T, weighed as the planner would (`WEIGHT_WAIT` + stops + the rest from T); board for the best T if no
  worse, the tie to the service. First tried without the wait (the coach is here): a circular coach Brno - Praha -
  Děčín then carried 2,445 passengers a day the long way round (Praha -> Brno via Děčín); with the wait, none, and
  the other cases did not change.
- The first to leave still wins: riders keep their planned change, so a regular service leaving first for it takes
  them back.

Prototype tests (same world as section 7, coach every 120 minutes, 24 hours; "boarded" counts boardings, many handed
back to the busy trains leaving first; "coach carried" the last two game months):

| Variant | Waiting at ends | Busy S / N carried | Coach carried | Generated = delivered + waiting + aboard |
|---|---|---|---|---|
| No coach | 48 | 11,580 / 11,640 | - | yes |
| Coach Brno - Děčín as a regular line | 132 | 5,820 / 5,820 | 5,760 | yes |
| **Coach as extra** | 27 | 11,115 / 11,130 | 525 | yes |
| Extra, waits 4 h for its slot, no hand-over | 25 | 8,850 / 8,880 | 2,790 | yes |
| **Extra, waits 4 h, with hand-over** | 25 | 11,325 / 11,400 | 255 | yes |
| Coach parallel to the south line, as extra | 0 | 5,250 | 540 | yes |

On the owner's save with the three Flixbus lines marked extra and 3 hours run: at Most, 1. náměstí 219 of 276
waiting would board (for Chomutov and Jirkov, ties with the local buses), at Louny 85 of 230, at Praha-Dejvice 17 of
638; a scan of a stop cost 0.1 to 1.7 ms. A stop served only by extra services gets no passengers (no route).
