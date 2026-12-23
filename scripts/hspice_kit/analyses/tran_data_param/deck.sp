* tran_data_param: `.tran data=` with a parameter as the second column
.param k=1
v1 a 0 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 time k
0 1
1n 3
2n 7
.enddata
.tran data=d1
.print tran v(b)
.end
