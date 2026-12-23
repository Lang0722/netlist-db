* data_unknown_last: a command that HSPICE does not know, after the last row
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.daa foo
.enddata
.dc data=d1
.print dc i(r1)
.end
