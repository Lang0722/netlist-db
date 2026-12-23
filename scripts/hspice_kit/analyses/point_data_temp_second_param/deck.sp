* point_data_temp_second_param: a column `temp` that is not the first, in a deck with a parameter `temp`
.param temp=5 k=1
v1 a 0 1
r1 a 0 'temp*1k'
r2 a 0 'k*1k' tc1=0.01
.data d1 k temp
1 25
2 75
.enddata
.dc data=d1
.op
.print dc i(r1) i(r2)
.end
