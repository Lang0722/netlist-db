* pwl_repeat_ac: `pwl(...) r ac 1`
v1 a 0 pwl(0 0.3 1n 1 2n 0.5) r ac 1
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
