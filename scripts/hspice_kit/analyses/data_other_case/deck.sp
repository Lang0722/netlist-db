* data_other_case: `data=D1` for the block `d1`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.enddata
.dc data=D1
.print dc i(r1)
.end
