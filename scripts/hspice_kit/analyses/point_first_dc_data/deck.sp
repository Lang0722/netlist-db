* point_first_dc_data: a `.dc` from 7, then a `.data` block from 4
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 7 8 1
.data d1 k
4
5
.enddata
.op
.print dc i(r1)
.end
