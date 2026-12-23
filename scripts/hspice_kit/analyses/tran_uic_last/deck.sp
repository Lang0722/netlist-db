* tran_uic_last: `uic` after a sweep
.param k=1
v1 a 0 1
r1 a b 'k*1k'
c1 b 0 1p ic=0.5
.tran 1n 2n sweep k 1 2 1 uic
.print tran v(b)
.end
