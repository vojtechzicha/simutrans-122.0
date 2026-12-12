# Walking links (documentation/fork-features/walking-links.md): two bus lines whose end stops P (30,10) and Q (34,10)
# are four tiles apart on two roads that do not meet. Line West: A (8,10) - P; line East: Q - C (58,10).
# Each stop reaches 2 tiles around it: the tile 36,10 is near Q only, 58,10 near C only.
newworld 70 30
waydesc Road_050
track 5 10 30 10
track 5 9 5 10
track 34 10 62 10
track 62 9 62 10
depot roaddepot_2000 5 9
depot roaddepot_2000 62 9
station CZR-Stops-ODIS_Bus-Empty-L 8 10
station CZR-Stops-ODIS_Bus-Empty-L 30 10
station CZR-Stops-ODIS_Bus-Empty-L 34 10
station CZR-Stops-ODIS_Bus-Empty-L 58 10
haltname 8 10 A
haltname 30 10 P
haltname 34 10 Q
haltname 58 10 C
vehicles CZ-ODIS-SOR_BN95-Green
busline West
stop 8 10 0 0 R
stop 30 10 0 0 R
endline
busline East
stop 34 10 0 0 R
stop 58 10 0 0 R
endline
convoy 5 9 West 2
convoy 62 9 East 2
run 5 0
