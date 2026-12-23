* data_element_line: an element line between the rows
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
r2 a 0 1k
2
.enddata
.dc data=d1
.print dc i(r1)
.end
