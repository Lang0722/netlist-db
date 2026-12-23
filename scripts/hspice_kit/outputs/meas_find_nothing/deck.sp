* meas_find_nothing: find v(b) with no at= and no when
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 find v(b)
.end
