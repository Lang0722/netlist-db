* point_inner_data_param: the rows of the inner block read the parameter of the outer loop
.param k=1 q=1
v1 a 0 1
r1 a 0 'q*1k'
.data d1 q
'k'
'k*2'
.enddata
.dc data=d1 sweep k 1 2 1
.op
.print dc i(r1)
.end
