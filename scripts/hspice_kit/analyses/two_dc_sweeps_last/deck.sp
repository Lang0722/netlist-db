* two_dc_sweeps_last: two `.dc` lines, the second with an outer loop
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc v2 5 6 1
.dc v1 3 4 1 sweep k 1 2 1
.print dc i(r1) v(b)
.end
