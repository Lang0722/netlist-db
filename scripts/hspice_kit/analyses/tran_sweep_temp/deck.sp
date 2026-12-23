* tran_sweep_temp: `.tran ... sweep temp`
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.tran 1n 1n sweep temp 25 75 50
.print tran i(r1) v(b)
.end
