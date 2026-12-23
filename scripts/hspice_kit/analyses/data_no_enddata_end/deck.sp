* data_no_enddata_end: a block with no `.enddata`, ended by `.end`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc data=d1
.print dc i(r1)
.data d1 k
1
2
.end
