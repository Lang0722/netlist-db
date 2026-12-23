* point_first_data_dc: a `.data` block from 4, then a `.dc` from 7
v1 a 0 1
r1 a 0 'k*1k+1k'
.data d1 k
4
5
.enddata
.dc k 7 8 1
.op
.print dc i(r1)
.end
