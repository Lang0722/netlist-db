* point_data_temp_outer_param: `sweep data=` whose first column is `temp`, in a deck with a parameter `temp`
.param temp=5
v1 a 0 1
r1 a 0 'temp*1k'
r2 a 0 1k tc1=0.01
.data d1 temp
25
75
.enddata
.dc v1 1 2 1 sweep data=d1
.op
.print dc i(r1) i(r2)
.end
