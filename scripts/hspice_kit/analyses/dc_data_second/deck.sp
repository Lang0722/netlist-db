* dc_data_second: a source, then `data=` with no word `sweep`
.param k=1
v1 a 0 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 k
1
3
.enddata
.dc v1 1 2 1 data=d1
.print dc v(b)
.end
