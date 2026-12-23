* point_undefined_two_lines: two `.dc` lines, one names the parameter
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 1 2 1
.dc v1 0 2 1
.print dc i(r1)
.end
