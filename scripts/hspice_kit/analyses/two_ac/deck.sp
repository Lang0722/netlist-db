* two_ac: two `.ac` lines, with `.meas`
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.ac lin 2 1k 2k
.ac lin 3 500k 700k
.print ac vm(b)
.meas ac m1 max vm(b)
.end
