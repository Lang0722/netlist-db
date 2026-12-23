* two_dc_same_source: two `.dc` lines of one source, with `.meas`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 0 1 1
.dc v1 5 6 1
.print dc v(a)
.meas dc m1 max v(a)
.meas dc m2 min v(a)
.end
