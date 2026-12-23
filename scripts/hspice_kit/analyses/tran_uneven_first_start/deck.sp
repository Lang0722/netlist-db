* tran_uneven_first_start: a first interval whose stop the step does not meet, and a start after it
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 3n 10n 2n 20n start=11n
.print tran v(b)
.meas tran m1 max v(b)
.meas tran m2 find v(b) at=9n
.end
