* data_no_rows: a `.data` block with no rows
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
.enddata
.dc data=d1
.print dc i(r1)
.end
