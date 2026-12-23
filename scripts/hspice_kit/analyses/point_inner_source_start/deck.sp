* point_inner_source_start: the start of an inner source loop reads the parameter of the outer loop
.param k=1
v1 a 0 1
r1 a 0 1k
.dc v1 'k' 'k*3' 'k' sweep k 1 3 1
.op
.print dc i(r1)
.end
