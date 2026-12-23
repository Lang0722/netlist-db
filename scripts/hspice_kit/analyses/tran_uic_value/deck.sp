* tran_uic_value: `uic=2`
v1 a 0 1
r1 a b 1k
c1 b 0 1p ic=0.5
.tran 1n 3n uic=2
.print tran v(b)
.end
