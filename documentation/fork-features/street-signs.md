# Street signs that face their driver (fork feature, no save change)

One-way signs on roads (one way, no entry, both on one tile, roundabout; `VZ-Signs-*` in the owner's pakset since the cleanup of
December 2026; the other road signs see below). All of them do the same (`single_way`): nobody leaves the tile towards `dir`, so the traffic comes from there. What
differs is who has to read them, and with that where they stand and which way they are turned:
- One way: the traffic that comes in, so at the end `dir`, on its right.
- No entry: whoever would come in at the other end. On a straight road that is opposite `dir`, on a bend it is not.
- Roundabout: stands on the ring, on the first tile after an arm, and faces the driver on that arm. The pictures of the object do
  that; it is chosen by `dir`.

The stock game chooses the picture by `dir` alone. On the owner's map (28 Dec 2026) 10,084 of 15,392 no entry signs stand on bends,
and every one was turned a quarter; also the no entry half of 647 combined signs. The owner suspected it ("prove they are in proper
orientation") and approved the new signs with the corrected direction ("this is the proper direction - once you are both happy, I
approve the signs").

- `roadsign_t::calc_street_sign_image` (`obj/roadsign.cc`), called from `calc_image` for every one-way road sign with
  `offset_left=0` outside tunnels: each sign stands at the end of the tile where its readers come in; the north and west end are
  drawn behind the vehicles, the south and east end in front of them (stock had north and east in front). On a slope and on a
  bridge ramp the post at the upper end is raised.
- `faces_exit=1` in the dat (`roadsign_desc_t::FACES_EXIT`, bit 15): a no entry sign, its picture goes by the way out. On a junction
  (several ways out) and in a tunnel it counts as a straight road.
- Since 28 Dec 2026, later the same day, also the other road signs, once they are drawn with `offset_left=0` (order to the pakset
  session, the owner: "2 yes"): a choose sign is for buses that leave the tile towards `dir` (`is_free_route`), so its readers
  come from the other end: `faces_exit=1`, pictures as for no entry. Minimum speed, road closed and end of choosing are for both
  directions: a sign at each end of the road that faces whoever comes in there, picture N faces north. On the owner's map about 90
  of them stood wrongly, all on bends (79 minimum speed, 6 choose, 3 end of choosing); road closed was right. The old objects have
  another `offset_left` and are drawn as before.
- Pictures 0-3 of every sign are for traffic from N, S, W, E on a straight road; for no entry the plate faces S, N, E, W.
- Both signs on one tile: pictures 0-3 show both posts on a straight road, and `part[0]`-`part[3]` the one way sign alone,
  `part[4]`-`part[7]` the no entry sign alone, in the same order (`has_parts`). The parts are kept in the list of cursor and icon.
  Never as pictures 4-11: a road sign with more than four pictures is a traffic light to every program without this feature; tried
  with the version before, it opened the streets both ways and the next save made that permanent. With the parts an older program
  shows pictures 0-3 and changes nothing (signs, directions and ways after 30 minutes, save and load are the same).
- When a road is changed, turned or loaded, `calc_image` runs again, so a sign turns with its road.

Tests: scenario `street_signs_facing` (4 straight pieces and 8 bends with each kind, a road laid on round a corner, save and load, the
map turned). Test objects: `tools/fork-street-signs`. Harness: `mksign NAME X Y DIR`, `expect_signface X Y BACK FRONT`, and for real
saves `countsigns`, `streets`, `swapsign`. Pictures of all cases and of a place in Brno: `Game-files/street-signs-directions` beside
the handover of the session Game.
