# Cars longer than a tile (fork fix, no save change)

Since 1 January 2027 (pakset commit b41ca409, "Everything a third larger") many coaches and units are 17 or 18 carunits long;
a tile has 16 (`CARUNITS_PER_TILE`). Stock assumes that a vehicle is never longer than a tile. The owner (1 Jan 2027): "waits on
the platform on schedule, then jumps forward".

Such a car can have its front on one tile and the next car's front two tiles on: it reaches over a whole tile on which no
vehicle of the train is registered. What went wrong, and what the fork does (`simconvoi.cc`):

- **Leaving a stop** (`can_go_alte_richtung`): vehicles two tiles apart were a broken train, which `vorfahren` laid out anew from
  the front's tile on: 4 to 11 tiles forward, past the signal, on track it had not reserved. Now vehicles may be as far apart as the
  length of the one in front explains, and the tile in between is put into the new route (`get_tiles_between`), so that it has no hole.
- **Rear in a curve**: the new route starts under the last vehicle and does not know the tile behind, so the direction of a car
  standing in a curve looked wrong and the train was pulled back by up to a tile. Trams always did this, metro trains of exactly
  four tiles now too. A rear car whose new direction is the way out of its curve stays where it is.
- **Reservation**: `drive_to` frees the tiles under the train on which no vehicle has its front, and loading reserved only the
  vehicles' tiles. Another train could have taken such a tile. `reserve_train_tiles` takes them all, at the start, after loading and after parting.
- **Loading** (`finish_rd`): the gap over a straight tile was counted as a diagonal one, so the train was moved at every load. The
  tiles in between are now read from the route.
- **Coupling**: `get_train_tiles` names the tiles in between too, so the row of two trains has no hole.

Not changed: a train whose cars got longer in the pakset is still set right once, at the next load. Trains are longer than before, so
some no longer fit their platforms, signals or tram stops; that is a matter of the map and the pakset.

Measured on a copy of the owner's save of 1 Jan 2027, 45 minutes: 58 jumps forward, 145 back and 147 times a free tile under a train
before, none of each after; 36 trains moved by loading before, none after. Scenario `long_cars`; harness `jumpwatch on`, `expect_jumps`.
