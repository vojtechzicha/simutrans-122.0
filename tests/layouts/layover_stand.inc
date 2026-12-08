# Layover behind a stand (Tábor, aut.nádraží, 2026-12-08): a road ring 10..40 x 12..24, stand-bay tiles on its top road
# at 32..36,12, an ordinary stop at 25,24, a depot at 11,11. North of the ring at 24,12 a side road: K 24,11 is a plain
# junction; east of it the plain tile P 25,11 leads only to the dead-end layover tile D 26,11 (its own waiting area,
# as 2785,3015 behind 2784,3015); north of K the junction 24,10 has the dead-end layover tile B 25,10 to its east,
# diagonal to D, so B and D are one stop but two waiting areas, and every way from D to B turns in D and goes back
# over P. Test objects of the stands from tests/addons/fork-standbays-placeholder.pak.
newworld 64 40
waydesc Road_050
track 10 12 40 12
track 40 12 40 24
track 40 24 10 24
track 10 24 10 12
track 24 12 24 10
track 24 11 26 11
track 24 10 25 10
track 11 11 11 12
depot roaddepot_2000 11 11
station VZ-Stations-BusLayover-DeadEnd 26 11
station VZ-Stations-BusLayover-DeadEnd 25 10
station ForkTest-StandBay-BothSides 32 12
station ForkTest-StandBay-BothSides 34 12
station ForkTest-StandBay-BothSides 36 12
station CZR-Stops-ODIS_Bus-Empty-L 25 24
station CZR-Stops-ODIS_Bus-Empty-L 15 24
haltname 26 11 Layover
haltname 32 12 Station
haltname 25 24 South
haltname 15 24 West
vehicles CZ-ODIS-SOR_BN95-Green
