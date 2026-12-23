* point_temp_column_as_param: a value reads `temp`, the first column of a block
v1 a 0 1
r1 a 0 'temp*1k+1k'
.data d1 temp k
25 1
75 2
.enddata
.dc data=d1
.op
.print dc i(r1)
.end
