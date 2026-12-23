* point_ac_inner_stop: the frequencies of an `.ac` read the parameter of the outer loop
.param k=1
v1 a 0 1 ac 1
r1 a 0 'k*1k'
.ac lin 2 'k*10' 'k*20' sweep k 1 3 1
.op
.print ac i(r1)
.end
