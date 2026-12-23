* point_data_temper_second: a value reads `temper`, the second column of a block
.param k=1
v1 a 0 1
r1 a 0 'temper*1k'
r2 a 0 'k*1k' tc1=0.01
.data d1 k temper
1 25
2 75
.enddata
.dc data=d1
.op
.print dc i(r1) i(r2)
.end
