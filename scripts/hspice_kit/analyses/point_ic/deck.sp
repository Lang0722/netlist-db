* point_ic: an `.ic` value that reads the parameter of the sweep
.param k=0.2
v1 a 0 1
r1 a b 1k
c1 b 0 1p
.ic v(b)='k'
.tran 0.1n 0.3n sweep k 0.2 0.6 0.4
.print tran v(b)
.end
