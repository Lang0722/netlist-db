* point_first_dc_param: the start reads a parameter
.param p=3
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 'p*2' 8 1
.op
.print dc i(r1)
.end
