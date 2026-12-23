* point_first_ac_column: the first column of an `.ac data=`, which is the frequency
v1 a 0 1
r1 a 0 'k*1k+1k'
.data d1 k
4
5
.enddata
.ac data=d1
.op
.print ac i(r1)
.end
