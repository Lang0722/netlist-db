* two_tran_if: two `.tran` lines, one of them in an `.if` branch that is taken
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.param k=1
.tran 1n 3n
.if (k==1)
.tran 2n 6n
.endif
.print tran v(b)
.meas tran m1 max v(b)
.end
