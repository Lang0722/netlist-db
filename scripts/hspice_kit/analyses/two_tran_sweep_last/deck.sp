* two_tran_sweep_last: a `.tran` line with no sweep, then one with a sweep
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.param k=1
r2 b 0 'k*1k'
.tran 1n 3n
.tran 2n 6n sweep k 1 2 1
.print tran v(b)
.meas tran m1 max v(b)
.end
