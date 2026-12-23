* data_row_undefined: a `.data` row with a parameter that no line defines
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
nosuch
.enddata
.dc data=d1
.print dc i(r1)
.end
