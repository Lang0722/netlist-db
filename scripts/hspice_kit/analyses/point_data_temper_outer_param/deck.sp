* point_data_temper_outer_param: a value reads `temper`, the first column of a block, in a deck with a parameter `temper`
.param temper=5
v1 a 0 1
r1 a 0 'temper*1k'
r2 a 0 1k tc1=0.01
.data d1 temper
25
75
.enddata
.dc data=d1
.op
.print dc i(r1) i(r2)
.end
