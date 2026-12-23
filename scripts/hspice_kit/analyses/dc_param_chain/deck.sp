* dc_param_chain: a parameter that reads the one of a sweep
.param k=1 j='k*2'
v1 a 0 1
r1 a 0 'j*1k'
.dc k 1 2 1
.print dc i(r1)
.end
