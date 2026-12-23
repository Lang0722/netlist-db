* tran_sweep_data_temp_first: `.tran ... sweep data=` with `temp` as the first of two columns
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.data d1 temp k
25 1
75 1.5
.enddata
.tran 1n 1n sweep data=d1
.print tran i(r1) v(b)
.end
