* data_no_enddata: a block with no `.enddata`, ended by the next command
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.dc data=d1
.print dc i(r1)
.end
