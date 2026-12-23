* data_after: a `.data` block after the line that uses it
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc data=d1
.print dc i(r1)
.data d1 k
1
2
.enddata
.end
