* data_no_enddata_element: an element line after the rows, with no `.enddata`
.param k=1
v1 a 0 1
.data d1 k
1
2
r1 a 0 'k*1k'
.dc data=d1
.print dc i(r1)
.end
