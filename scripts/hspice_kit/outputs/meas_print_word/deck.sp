* meas_print_word: print 0 with no =
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 max v(a) print 0
.end
