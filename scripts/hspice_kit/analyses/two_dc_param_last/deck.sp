* two_dc_param_last: a `.dc` line of a source, then one of a parameter
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc v2 5 6 1
.dc k 2 3 1
.print dc i(r1) v(b)
.meas dc m1 max i(r1)
.meas dc m2 max v(b)
.end
