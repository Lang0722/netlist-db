* pwl_repeat_dc: `pwl(...) r dc 1`
v1 a 0 pwl(0 0.3 1n 1 2n 0.5) r dc 1
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
