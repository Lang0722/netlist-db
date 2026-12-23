* tran_sweep_source: a `sweep` of a source
v1 a 0 1
r1 a b 1k
c1 b 0 1p
.tran 1n 2n sweep v1 1 2 1
.print tran v(b)
.end
