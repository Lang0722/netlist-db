* point_undefined_tran_sweep: the outer loop of a `.tran` names the parameter
v1 a 0 1
r1 a 0 'k*1k+1k'
.tran 1n 2n sweep k 1 2 1
.print tran i(r1)
.end
