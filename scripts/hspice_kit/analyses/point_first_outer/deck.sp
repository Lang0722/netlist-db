* point_first_outer: the inner loop has `k` from 3, the outer one `k` from 7
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 3 5 1 sweep k 7 8 1
.op
.print dc i(r1)
.end
