* meas_name_digit: a result name that starts with a digit
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran 1m max v(a)
.end
