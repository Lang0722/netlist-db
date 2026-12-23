* tran_uneven_near: a stop that is a little after a step
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 3n 9.0000001n
.print tran v(b)
.meas tran m1 max v(b)
.meas tran m2 find v(b) at=9n
.end
