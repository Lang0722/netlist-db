* data_short_row: three values for two columns
.param q=1
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
r2 a 0 'q*1k'
.data d1 k q
1 2
3
.enddata
.dc data=d1
.print dc i(r1) i(r2)
.end
