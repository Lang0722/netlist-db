* point_parameter_twice: two loops of one parameter
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc k 1 2 1 sweep k 3 4 1
.print dc i(r1)
.end
