* dc_sweep_data: a source, then `sweep data=`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.enddata
.dc v1 1 2 1 sweep data=d1
.print dc i(v1)
.end
