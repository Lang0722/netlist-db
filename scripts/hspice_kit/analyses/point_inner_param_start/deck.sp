* point_inner_param_start: the start and the step of an inner parameter loop read the parameter of the outer loop
.param k=1 q=1
v1 a 0 1
r1 a 0 'q*1k'
.dc q 'k' 'k*3' 'k' sweep k 1 3 1
.op
.print dc i(r1)
.end
