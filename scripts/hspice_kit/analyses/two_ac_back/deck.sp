* two_ac_back: two `.ac` lines, the higher frequencies first
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.ac lin 3 500k 700k
.ac lin 2 1k 2k
.print ac vm(b)
.meas ac m1 max vm(b)
.end
