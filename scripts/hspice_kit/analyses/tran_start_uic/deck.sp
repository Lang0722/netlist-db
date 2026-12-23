* tran_start_uic: `start=`, then `uic`
v1 a 0 1
r1 a b 1k
c1 b 0 1p ic=0.5
.tran 1n 5n start=2n uic
.print tran v(b)
.end
