* point_first_no_op: no `.op`: the first point of a `.dc` of a source
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc v1 0 2 1
.dc k 3 5 1
.print dc i(r1)
.end
