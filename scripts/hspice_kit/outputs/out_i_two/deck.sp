* out_i_two: i(r1,r2)
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.tran 1n 2n
.print tran i(r1,r2) v(a)
.end
