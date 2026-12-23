* point_dc_stop: the stop of the inner loop reads the parameter of the outer loop
.param k=1
v1 a 0 1
r1 a 0 1k
.dc v1 0 'k' 1 sweep k 1 3 1
.print dc i(r1)
.end
