# A station whose platform lies in its throat, between the station boundary and the platform signals: a small
# rebuild of Čachovice (line 062, S31 and R22, 2026-12-21), turned so that the real north (Luštěnice) is west.
# W: 2 tracks (y 20, 21; platforms x 12..17), P both ends, LT W at 22, depot at the west end.
# Single track 23..39.
# C (Čachovice): LT E at 40, switch 41 (y 20 straight on, y 21 to the side).
#   y 20: platform 42..46 ("track 2", in the throat: no signal of its own), switch 47 (y 19 to the side), plain 48..53
#   y 19: platform 48..53 ("track 1", reached from the west only over track 2)
#   y 21: plain 41..45, switch 45 (y 22 to the side), platform 46..53 ("track 3")
#   y 22: platform 46..53 ("track 4")
#   P W (towards W) at 48,19 48,20 46,21 46,22; P E at 53 on y 19..22; y 19 and y 22 join at 54, y 21 at 56.
# Single track from LT W at 57 to LT E at 72 into E (2 tracks, platforms 76..81, P both ends, depot at the east end).
newworld 100 40
waydesc Rail_120_Tracks
track 6 20 90 20
depot TrainDepot 6 20
depot TrainDepot 90 20
track 10 20 10 21
track 10 21 20 21
track 20 21 20 20
stations ConcretePlatformTrainStop 12 17 20
stations ConcretePlatformTrainStop 12 17 21
sign VZ-Signals-D1-New-P 11 20 W
sign VZ-Signals-D1-New-P 11 21 W
sign VZ-Signals-D1-New-P 18 20 E
sign VZ-Signals-D1-New-P 18 21 E
sign VZ-Signals-D1-New-LT 22 20 W
track 41 20 41 21
track 41 21 56 21
track 56 21 56 20
track 45 21 45 22
track 45 22 54 22
track 54 22 54 21
track 47 20 47 19
track 47 19 54 19
track 54 19 54 20
stations ConcretePlatformTrainStop 42 46 20
stations ConcretePlatformTrainStop 46 53 21
stations ConcretePlatformTrainStop 46 53 22
# track 1 joins the stop over station tiles on y 20 that are taken away again (in the real station a bus stop joins them)
stations ConcretePlatformTrainStop 48 53 20
stations ConcretePlatformTrainStop 48 53 19
remove 48 20
remove 49 20
remove 50 20
remove 51 20
remove 52 20
remove 53 20
sign VZ-Signals-D1-New-LT 40 20 E
sign VZ-Signals-D1-New-P 48 19 W
sign VZ-Signals-D1-New-P 48 20 W
sign VZ-Signals-D1-New-P 46 21 W
sign VZ-Signals-D1-New-P 46 22 W
sign VZ-Signals-D1-New-P 53 19 E
sign VZ-Signals-D1-New-P 53 20 E
sign VZ-Signals-D1-New-P 53 21 E
sign VZ-Signals-D1-New-P 53 22 E
sign VZ-Signals-D1-New-LT 57 20 W
sign VZ-Signals-D1-New-LT 72 20 E
track 74 20 74 21
track 74 21 84 21
track 84 21 84 20
stations ConcretePlatformTrainStop 76 81 20
stations ConcretePlatformTrainStop 76 81 21
sign VZ-Signals-D1-New-P 75 20 W
sign VZ-Signals-D1-New-P 75 21 W
sign VZ-Signals-D1-New-P 82 20 E
sign VZ-Signals-D1-New-P 82 21 E
vehicles VZ-CeskeDrahy-843-najbrt2-843 VZ-CeskeDrahy-843-najbrt2-043 VZ-CeskeDrahy-843-najbrt2-843
