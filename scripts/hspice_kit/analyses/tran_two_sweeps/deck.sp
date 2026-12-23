* tran_two_sweeps: two sweeps of a `.tran`
.param k=1 q=1
v1 a 0 1
r1 a b 'k*1k'
c1 b 0 1p
r2 b 0 'q*1k'
.tran 1n 2n sweep k 1 2 1 sweep q 1 2 1
.print tran v(b)
.end
