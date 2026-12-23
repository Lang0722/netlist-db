* point_tran_stop: the stop of the `.tran` line reads the parameter of the sweep
.param k=2n
v1 a 0 1
r1 a 0 1k
.tran 1n 'k' sweep k 2n 4n 2n
.print tran i(r1)
.end
