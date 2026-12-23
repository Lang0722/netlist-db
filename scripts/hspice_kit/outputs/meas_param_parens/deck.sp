* meas_param_parens: param=(m1*2)
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 max v(a)
.meas tran m2 param=(m1*2)
.end
