* tran_sweep_data: `sweep data=`, two columns, one of them `temp`
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
.data d1 k temp
1 25
2 75
.enddata
.tran 1n 1n sweep data=d1
.print tran i(r1)
.end
