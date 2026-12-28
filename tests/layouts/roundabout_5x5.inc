# The same with a 5x5 ring (12 places to stand on the ring instead of 4).
newworld 64 64
waydesc Road_050
track 32 20 32 30
track 32 34 32 44
track 20 32 30 32
track 34 32 44 32
track 30 30 34 30
track 34 30 34 34
track 34 34 30 34
track 30 34 30 30
# one-way corners, counterclockwise (the direction is the one a bus drives in when it enters the corner)
sign VZ-Signs-RoundAbout 30 30 W
sign VZ-Signs-RoundAbout 30 34 S
sign VZ-Signs-RoundAbout 34 34 E
sign VZ-Signs-RoundAbout 34 30 N
track 24 30 24 32
depot roaddepot_2000 24 30
station CZR-Stops-ODIS_Bus-Empty-L 32 20
station CZR-Stops-ODIS_Bus-Empty-L 32 44
station CZR-Stops-ODIS_Bus-Empty-L 20 32
station CZR-Stops-ODIS_Bus-Empty-L 44 32
vehicles CZ-ODIS-SOR_BN95-Green
busline NS
stop 32 20 0 0 R
stop 32 44 0 0 R
endline
busline WE
stop 20 32 0 0 R
stop 44 32 0 0 R
endline
busline NE
stop 32 20 0 0 R
stop 44 32 0 0 R
endline
busline ES
stop 44 32 0 0 R
stop 32 44 0 0 R
endline
busline SW
stop 32 44 0 0 R
stop 20 32 0 0 R
endline
busline WN
stop 20 32 0 0 R
stop 32 20 0 0 R
endline
