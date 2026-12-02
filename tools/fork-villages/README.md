# Village halls: placeholder test objects

The centre of a village (documentation/fork-regions-plan.md, section 4). The real halls are drawn in the pakset repo
(`VZ-VillageHalls-city`); these two are only for the headless tests.

## Dat keys (fork makeobj only)

```
Obj=building
type=villagehall         building_desc_t::village_hall (40); a stock makeobj stops with "obsolete type",
                         a stock or older fork exe logs "unknown subtype" and ignores the object
dims=1,1,4               1x1 only (larger halls are ignored at load); layout 0 front south (+y), 1 east, 2 north, 3 west
level=1                  ignored: a hall generates passengers at half its city's town hall level
intro_year=...           the game picks among the halls available that year in the tile's climate, seeded by the position
```

## Building

`old.png` and `new.png` are made by `make_placeholder_png.py` (standard library only): a block with the front edge in
red, summer and snow rows. Build the test pak with the fork's makeobj:

```
make makeobj
cd tools/fork-villages && ../../build/default/makeobj/makeobj pak128 ../../tests/addons/fork-villages-placeholder.pak villagehalls.dat
```
