* meas_names: names of a result: a word of the line, quotes, other characters
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran max max v(a)
.meas tran dc max v(b)
.meas tran 'm1' max v(a)
.meas tran m.1-x[2] max v(b)
.end
