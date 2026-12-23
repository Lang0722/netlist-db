* meas_when_no_value_rise: when v(a) rise=1, no value
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 when v(a) rise=1
.end
