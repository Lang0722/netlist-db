* op_after_dc_temp: `.dc temp`, then `.op`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.dc temp 25 75 50
.op
.print dc i(r1) i(r2)
.end
