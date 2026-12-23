* point_undefined_tran: a `.tran` after the `.dc` that names the parameter
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 1 2 1
.tran 1n 2n
.print dc i(r1)
.print tran i(r1)
.end
