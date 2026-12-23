* two_dc_param: a `.dc` line of a parameter, then one of a source
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc k 2 3 1
.dc v2 5 6 1
.print dc i(r1) v(b)
.meas dc m1 max i(r1)
.meas dc m2 max v(b)
.end
