* two_tran_long_short: two `.tran` lines, the longer one first
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 2n 6n
.tran 1n 3n
.print tran v(b)
.meas tran m1 max v(b)
.meas tran m2 find v(b) at=2.5n
.end
