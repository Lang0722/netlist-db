* meas_op: .meas op
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.op
.meas op m1 find v(a) at=0
.end
