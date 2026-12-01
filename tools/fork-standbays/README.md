# Stand bays: placeholder test objects

Road stops whose bays are bus stands (documentation/fork-features/stand-bays.md). The real objects are drawn in the pakset repo
(`VZ-BusStations-road`); these are only for the headless tests (`tests/scenarios/standbays_pulse.txt`).

## Dat keys (fork makeobj only)

```
Obj=building
type=stop
waytype=road
enables_pax=1            (the stop must handle passengers, or nobody boards)
layover=2  standbay=1    both kerbs are stands; 2 layouts (0 N-S, 1 E-W)
layover=2  standbay=2    mixed: a stand on one kerb, a waiting bay on the other; 4 layouts by the stand's side
                         (0 east, 1 north, 2 west, 3 south), placed facing the side without a road, flipped by
                         building it again on its tile
layover=1  standbay=1    one stand on one kerb (the outer bay of a one-side layover); 4 layouts as above
```

Bay centres from the road centre line: stand bays 0.36 (both kerbs and mixed), the waiting bay of a mixed tile 0.40,
a one-side stand 0.415. In right-hand traffic the east kerb is the northbound stand, the west kerb southbound, the
south kerb eastbound and the north kerb westbound.

A stock makeobj ignores `standbay`, and an exe without stand bays reads such a tile as a plain layover tile.

## Building

`standbays.png` is made by `make_placeholder_png.py` (standard library only): blue kerb strips for stands, grey for
waiting bays. Build the test pak with the fork's makeobj:

```
make makeobj
cd tools/fork-standbays && ../../build/default/makeobj/makeobj pak128 ../../tests/addons/fork-standbays-placeholder.pak standbays.dat
```
