* point_data_temper_of_param: a `.data` block whose first column is `temper`, in a deck with a parameter `temp`
.param temp=5
v1 a 0 1
r1 a 0 'temp*1k'
r2 a 0 1k tc1=0.01
.data d1 temper
25
75
.enddata
.dc data=d1
.op
.print dc i(r1) i(r2)
.end
