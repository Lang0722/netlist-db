* meas_name_twice_case: the same result name in another letter case
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 max v(a)
.meas tran M1 max v(b)
.end
