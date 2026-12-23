* point_temp_line_of_param: `.temp 75` in a deck with a parameter `temp`
.param temp=5
v1 a 0 1
r1 a 0 'temp*1k'
r2 a 0 1k tc1=0.01
.temp 75
.op
.dc v1 1 2 1
.print dc i(r1) i(r2)
.end
