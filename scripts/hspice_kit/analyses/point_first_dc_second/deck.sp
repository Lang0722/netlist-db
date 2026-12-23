* point_first_dc_second: the second variable of a `.dc`
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc v1 0 1 1 k 3 5 1
.op
.print dc i(r1)
.end
