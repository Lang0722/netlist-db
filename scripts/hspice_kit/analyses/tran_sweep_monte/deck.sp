* tran_sweep_monte: `sweep monte=2`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.tran 1n 1n sweep monte=2
.print tran i(r1)
.end
