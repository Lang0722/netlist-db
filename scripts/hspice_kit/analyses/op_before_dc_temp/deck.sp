* op_before_dc_temp: `.op`, then `.dc temp`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.op
.dc temp 25 75 50
.print dc i(r1) i(r2)
.end
