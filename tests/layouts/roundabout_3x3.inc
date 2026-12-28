# A 3x3 one-way roundabout at 32,32 (the owner's rondels, Praha Jizni Mesto 2026-12-20) with four arms to
# terminal stops at 32,20 / 32,44 / 20,32 / 44,32, a depot at 24,30, and six two-stop bus lines: NS and WE straight, NE, ES, SW
# and WN turning left one way and right back.
newworld 64 64
waydesc Road_050
track 32 20 32 31
track 32 33 32 44
track 20 32 31 32
track 33 32 44 32
track 31 31 33 31
track 33 31 33 33
track 33 33 31 33
track 31 33 31 31
# one-way corners, counterclockwise (the direction is the one a bus drives in when it enters the corner)
sign VZ-Signs-RoundAbout 31 31 W
sign VZ-Signs-RoundAbout 31 33 S
sign VZ-Signs-RoundAbout 33 33 E
sign VZ-Signs-RoundAbout 33 31 N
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
