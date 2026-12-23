* data_row_param: a `.data` row with a parameter
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.param p=2
.data d1 k
1
p
.enddata
.dc data=d1
.print dc i(r1)
.end
