* tran_sweep_data_temper: `temper` as the second column, read by a value
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.data d1 k temper
1 25
1.5 75
.enddata
.tran 1n 1n sweep data=d1
.print tran i(r1) v(b)
.end
