# Stand bays (2026-11-29, the Pelhřimov plan): two parallel lanes of 7 stand-bay tiles between the top and bottom of a
# road ring 10..34 x 6..22. Lane A (x 20, y 10..16) has stand bays on both kerbs (east kerb: northbound stands, west
# kerb: southbound); lane B (x 21) has mixed tiles, the stand on the west kerb (southbound) and a waiting bay on the
# east kerb. Through stops North 27,6, South 27,22, East 34,14, West 10,14; depot at 12,5. Test objects from
# tests/addons/fork-standbays-placeholder.pak (tools/fork-standbays).
newworld 64 64
waydesc Road_050
track 10 6 34 6
track 34 6 34 22
track 34 22 10 22
track 10 22 10 6
track 20 6 20 22
track 21 6 21 22
track 12 5 12 6
depot roaddepot_2000 12 5
station ForkTest-StandBay-BothSides 20 10
station ForkTest-StandBay-BothSides 20 11
station ForkTest-StandBay-BothSides 20 12
station ForkTest-StandBay-BothSides 20 13
station ForkTest-StandBay-BothSides 20 14
station ForkTest-StandBay-BothSides 20 15
station ForkTest-StandBay-BothSides 20 16
# mixed: built facing east (no road there), built again to turn the stand to the west kerb
station ForkTest-StandBay-Mixed 21 10
station ForkTest-StandBay-Mixed 21 10
station ForkTest-StandBay-Mixed 21 11
station ForkTest-StandBay-Mixed 21 11
station ForkTest-StandBay-Mixed 21 12
station ForkTest-StandBay-Mixed 21 12
station ForkTest-StandBay-Mixed 21 13
station ForkTest-StandBay-Mixed 21 13
station ForkTest-StandBay-Mixed 21 14
station ForkTest-StandBay-Mixed 21 14
station ForkTest-StandBay-Mixed 21 15
station ForkTest-StandBay-Mixed 21 15
station ForkTest-StandBay-Mixed 21 16
station ForkTest-StandBay-Mixed 21 16
station CZR-Stops-ODIS_Bus-Empty-L 27 6
station CZR-Stops-ODIS_Bus-Empty-L 27 22
station CZR-Stops-ODIS_Bus-Empty-L 34 14
station CZR-Stops-ODIS_Bus-Empty-L 10 14
haltname 20 10 Station
haltname 27 6 North
haltname 27 22 South
haltname 34 14 East
haltname 10 14 West
vehicles CZ-ODIS-SOR_BN95-Green
