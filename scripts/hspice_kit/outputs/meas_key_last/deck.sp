* meas_key_last: a key that HSPICE does not know
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 max v(a) foo=1
.end
