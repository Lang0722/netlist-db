* dc_data_sweep: `data=`, then a sweep of a source
.param k=1
v1 a 0 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 k
1
3
.enddata
.dc data=d1 sweep v1 1 2 1
.print dc v(b)
.end
