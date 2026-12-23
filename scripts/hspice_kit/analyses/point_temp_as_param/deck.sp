* point_temp_as_param: a value reads `temp`, which a `.dc` sweeps
v1 a 0 1
r1 a 0 'temp*1k+1k'
.dc temp 25 75 50
.op
.print dc i(r1)
.end
