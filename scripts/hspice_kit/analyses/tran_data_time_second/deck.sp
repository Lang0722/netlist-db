* tran_data_time_second: `.tran data=` with `time` as the second column
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.data d1 k time
0 0
1n 5n
2n 6n
.enddata
.tran data=d1
.print tran i(r1)
.end
