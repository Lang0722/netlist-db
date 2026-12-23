* point_first_before: a `.param` line after the `.dc` defines it
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 3 5 1
.op
.param k=9
.print dc i(r1)
.end
