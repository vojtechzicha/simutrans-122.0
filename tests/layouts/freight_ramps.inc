# A single-track line with a 2-track passing station and a station whose two outer tracks are goods
# ramps, a small rebuild of Hradčovice and Uherský Brod (line 341, 2026-12-02). East-west along y 20:
# A: terminus, 5 tracks (y 18..22; x 10..17), P E at 18, depot on a spur in its throat, LT W at 24
# B: LT E at 40, 2 tracks (y 19, 20; x 44..49), P W at 43 and P E at 50, LT W at 56 (Hradčovice)
# C: LT E at 70, 5 tracks (y 18..22; x 74..81), y 19..21 passenger platforms, y 18 and 22 goods
#    ramps (Asfaltova_nakladaci_rampa), P W at 73 and P E at 82, LT W at 88 (Uherský Brod)
# D: LT E at 100, terminus, 5 tracks (y 18..22; x 104..111), P W at 103
newworld 120 40
waydesc Rail_120_Tracks
# A
track 10 20 24 20
track 19 18 19 22
track 10 18 19 18
track 10 19 19 19
track 10 21 19 21
track 10 22 19 22
stations ConcretePlatformTrainStop 10 17 18
stations ConcretePlatformTrainStop 10 17 19
stations ConcretePlatformTrainStop 10 17 20
stations ConcretePlatformTrainStop 10 17 21
stations ConcretePlatformTrainStop 10 17 22
sign VZ-Signals-D1-New-P 18 18 E
sign VZ-Signals-D1-New-P 18 19 E
sign VZ-Signals-D1-New-P 18 20 E
sign VZ-Signals-D1-New-P 18 21 E
sign VZ-Signals-D1-New-P 18 22 E
sign VZ-Signals-D1-New-LT 24 20 W
track 21 20 21 23
depot TrainDepot 21 23
# single track A - B
track 24 20 41 20
sign VZ-Signals-D1-New-LT 40 20 E
# B
track 41 20 53 20
track 41 19 52 19
track 41 19 41 20
track 52 19 52 20
stations ConcretePlatformTrainStop 44 49 19
stations ConcretePlatformTrainStop 44 49 20
sign VZ-Signals-D1-New-P 43 19 W
sign VZ-Signals-D1-New-P 43 20 W
sign VZ-Signals-D1-New-P 50 19 E
sign VZ-Signals-D1-New-P 50 20 E
# single track B - C
track 53 20 71 20
sign VZ-Signals-D1-New-LT 56 20 W
sign VZ-Signals-D1-New-LT 70 20 E
# C
track 71 18 71 22
track 85 18 85 22
track 71 18 85 18
track 71 19 85 19
track 71 20 85 20
track 71 21 85 21
track 71 22 85 22
stations ConcretePlatformTrainStop 74 81 19
stations ConcretePlatformTrainStop 74 81 20
stations ConcretePlatformTrainStop 74 81 21
stations Asfaltova_nakladaci_rampa 74 81 18
stations Asfaltova_nakladaci_rampa 74 81 22
sign VZ-Signals-D1-New-P 73 18 W
sign VZ-Signals-D1-New-P 73 19 W
sign VZ-Signals-D1-New-P 73 20 W
sign VZ-Signals-D1-New-P 73 21 W
sign VZ-Signals-D1-New-P 73 22 W
sign VZ-Signals-D1-New-P 82 18 E
sign VZ-Signals-D1-New-P 82 19 E
sign VZ-Signals-D1-New-P 82 20 E
sign VZ-Signals-D1-New-P 82 21 E
sign VZ-Signals-D1-New-P 82 22 E
track 85 20 101 20
sign VZ-Signals-D1-New-LT 88 20 W
# single track C - D
sign VZ-Signals-D1-New-LT 100 20 E
# D
track 101 18 101 22
track 101 18 111 18
track 101 19 111 19
track 101 20 111 20
track 101 21 111 21
track 101 22 111 22
stations ConcretePlatformTrainStop 104 111 18
stations ConcretePlatformTrainStop 104 111 19
stations ConcretePlatformTrainStop 104 111 20
stations ConcretePlatformTrainStop 104 111 21
stations ConcretePlatformTrainStop 104 111 22
sign VZ-Signals-D1-New-P 103 18 W
sign VZ-Signals-D1-New-P 103 19 W
sign VZ-Signals-D1-New-P 103 20 W
sign VZ-Signals-D1-New-P 103 21 W
sign VZ-Signals-D1-New-P 103 22 W
