* point_uic_poi: `uic` and a sweep of `poi`
.param k=1
v1 a 0 1
r1 a b 'k*1k'
c1 b 0 1p
.tran 0.1n 0.2n uic sweep k poi 2 1 2
.print tran v(b)
.end
