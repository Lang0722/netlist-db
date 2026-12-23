* meas_param_unknown_function: an undefined function of the result of another measure, in param=
v1 a 0 1
r1 a 0 1k
.tran 1n 2n
.meas tran m1 max v(a)
.meas tran m2 param='nofun(m1)*2'
.end
