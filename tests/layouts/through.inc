# Through trains (fork, 122.24): Brno (x 10..13) - Praha (60..63) - Decin (110..113), three parallel tracks: y 20 the
# south line Brno - Praha, y 21 the north line Praha - Decin, y 22 the through train. The stations of a place join
# into one stop across the tracks.
newworld 130 40
waydesc Rail_120_Tracks
track 6 20 122 20
track 6 21 122 21
track 6 22 122 22
stations ConcretePlatformTrainStop 10 13 20
stations ConcretePlatformTrainStop 10 13 21
stations ConcretePlatformTrainStop 10 13 22
stations ConcretePlatformTrainStop 60 63 20
stations ConcretePlatformTrainStop 60 63 21
stations ConcretePlatformTrainStop 60 63 22
stations ConcretePlatformTrainStop 110 113 20
stations ConcretePlatformTrainStop 110 113 21
stations ConcretePlatformTrainStop 110 113 22
depot TrainDepot 6 20
depot TrainDepot 122 21
depot TrainDepot 6 22
haltname 10 20 Brno
haltname 60 20 Praha
haltname 110 20 Decin
line North
stop 63 21
timetable 20 0
stop 110 21
endline
vehicles 1Benst162t Passagierwagen Passagierwagen
convoy 122 21 North
