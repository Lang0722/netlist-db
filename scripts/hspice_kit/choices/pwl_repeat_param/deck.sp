* pwl_repeat_param: `pwl(...) r q` with a parameter q
.param q=1n
v1 a 0 pwl(0 0.3 1n 1 2n 0.5) r q
r1 a 0 1k
.tran 1n 6n
.print tran v(a)
.end
