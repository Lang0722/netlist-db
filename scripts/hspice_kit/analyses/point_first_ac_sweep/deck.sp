* point_first_ac_sweep: the outer loop of an `.ac`
v1 a 0 1
r1 a 0 'k*1k+1k'
.ac lin 1 1k 1k sweep k 3 5 1
.op
.print ac i(r1)
.end
