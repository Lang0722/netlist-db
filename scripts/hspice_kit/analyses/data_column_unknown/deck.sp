* data_column_unknown: a column that no parameter has
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k zz
1 5
2 6
.enddata
.dc data=d1
.print dc i(r1)
.end
