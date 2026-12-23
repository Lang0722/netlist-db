* point_uic_three: `uic` and a sweep of three points
.param k=1
v1 a 0 1
r1 a b 'k*1k'
c1 b 0 1p
.tran 0.1n 0.2n uic sweep k 1 3 1
.print tran v(b)
.end
