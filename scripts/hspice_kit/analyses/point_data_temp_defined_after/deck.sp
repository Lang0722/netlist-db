* point_data_temp_defined_after: a column `temp` and a parameter that a chain reads
.param q='temp*2' temp=5
v1 a 0 1
r1 a 0 'q*1k'
.data d1 temp
25
75
.enddata
.dc data=d1
.op
.print dc i(r1)
.end
