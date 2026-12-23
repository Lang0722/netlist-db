* tran_data_sweep: `.tran data=`, then a sweep of a parameter
.param k=1
v1 a 0 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 time
0
1n
2n
.enddata
.tran data=d1 sweep k 1 3 2
.print tran v(b)
.end
