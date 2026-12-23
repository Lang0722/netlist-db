* point_undefined_ic: an `.ic` line reads it
v1 a 0 1
r1 a b 1k
c1 b 0 1p
.ic v(b)='k*0.1'
.tran 0.1n 0.2n sweep k 1 2 1
.print tran v(b)
.end
