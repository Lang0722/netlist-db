* point_inner_param_stop: the stop of an inner parameter loop reads the parameter of the outer loop
.param k=1 q=1
v1 a 0 1
r1 a 0 'q*1k+1k'
.dc q 0 'k' 1 sweep k 1 3 1
.op
.print dc i(r1)
.end
