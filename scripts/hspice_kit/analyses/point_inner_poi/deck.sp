* point_inner_poi: the values of an inner `poi` read the parameter of the outer loop
.param k=1 q=1
v1 a 0 1
r1 a 0 'q*1k'
.dc q poi 2 'k' 'k*2' sweep k 1 2 1
.op
.print dc i(r1)
.end
