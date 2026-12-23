* two_tran_sweep: a `.tran` line with a sweep, then one with none
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.param k=1
r2 b 0 'k*1k'
.tran 1n 3n sweep k 1 2 1
.tran 2n 6n
.print tran v(b)
.meas tran m1 max v(b)
.end
