* point_source_as_param: a value reads the name of the source that a `.dc` sweeps
v1 a 0 1
r1 a 0 'v1*1k+1k'
.dc v1 3 5 1
.op
.print dc i(r1)
.end
