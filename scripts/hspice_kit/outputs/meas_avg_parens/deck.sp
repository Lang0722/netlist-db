* meas_avg_parens: avg(i(v1)*-v(a)) from= to=
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 avg(i(v1)*-v(a)) from=0 to=4n
.end
