* point_undefined_data_op: `.op` and a parameter that only a `.data` block names
v1 a 0 1
r1 a 0 'k*1k+1k'
.data d1 k
1
2
.enddata
.dc data=d1
.op
.print dc i(r1)
.end
