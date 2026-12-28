# Street signs: placeholder test objects

Road signs for the headless test `tests/scenarios/street_signs_facing.txt` (documentation/fork-features/street-signs.md). The real ones
are drawn in the pakset repo (`VZ-Signs-*`). `python3 make_signs.py ../../build/default/makeobj/makeobj` (needs Pillow and the fork's
makeobj) writes `tests/addons/fork-street-signs-placeholder.pak`.

Dat keys (fork makeobj only): `faces_exit=1` a no entry sign, turned to the way out; `part[0]`-`part[7]` the one way sign and the no
entry sign alone, for a combined sign. A stock makeobj ignores them.
