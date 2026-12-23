* op_after_dc_param: `.dc k` with a `.param k`, then `.op`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc k 3 5 1
.op
.print dc i(r1)
.end
