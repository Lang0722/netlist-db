* two_ac_sweep: two `.ac` lines, the first with an outer loop
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.param k=1
r2 b 0 'k*1k'
.ac lin 2 1k 2k sweep k 1 2 1
.ac lin 3 500k 700k
.print ac vm(b)
.end
