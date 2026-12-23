* op_dc_temp_no_op: no `.op`: `.dc temp` and then `.tran`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.dc temp 25 75 50
.tran 1n 2n
.print dc i(r1) i(r2)
.print tran i(r1) i(r2)
.end
