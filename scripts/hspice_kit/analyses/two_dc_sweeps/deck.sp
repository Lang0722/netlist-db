* two_dc_sweeps: two `.dc` lines, the first with an outer loop
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc v1 3 4 1 sweep k 1 2 1
.dc v2 5 6 1
.print dc i(r1) v(b)
.end
