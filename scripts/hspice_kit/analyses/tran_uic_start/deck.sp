* tran_uic_start: `uic`, then `start=`
v1 a 0 1
r1 a b 1k
c1 b 0 1p ic=0.5
.tran 1n 5n uic start=2n
.print tran v(b)
.end
