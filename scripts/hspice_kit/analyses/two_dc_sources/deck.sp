* two_dc_sources: two `.dc` lines of two sources
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc v1 3 4 1
.dc v2 5 6 1
.print dc v(a) v(b)
.meas dc m1 max v(a)
.meas dc m2 max v(b)
.end
