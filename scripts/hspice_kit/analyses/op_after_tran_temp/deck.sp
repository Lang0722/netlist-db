* op_after_tran_temp: `.tran sweep temp`, then `.op`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.tran 1n 2n sweep temp 25 75 50
.op
.print tran i(r1) i(r2)
.end
