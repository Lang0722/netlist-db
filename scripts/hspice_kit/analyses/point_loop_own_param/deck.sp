* point_loop_own_param: the numbers of a loop read the parameter that it changes
.param k=2
v1 a 0 1
r1 a 0 'k*1k'
.dc k 1 'k+2' 1
.op
.print dc i(r1)
.end
