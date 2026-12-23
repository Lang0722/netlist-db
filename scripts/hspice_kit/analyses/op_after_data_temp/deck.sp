* op_after_data_temp: a `.data` block with `temp`, then `.op`
v1 a 0 1
r1 a 0 'temper*10+1k'
r2 a 0 1k tc1=0.01
.data d1 temp
25
75
.enddata
.dc data=d1
.op
.print dc i(r1) i(r2)
.end
