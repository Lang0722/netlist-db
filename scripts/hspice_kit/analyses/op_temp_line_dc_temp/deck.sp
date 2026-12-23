* op_temp_line_dc_temp: `.temp 50`, `.dc temp` and `.op`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.temp 50
.dc temp 25 75 50
.op
.print dc i(r1) i(r2)
.end
