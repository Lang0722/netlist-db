* dc_temp_data: `.dc data=` whose rows have two columns, a source and `temp`
v1 a 0 1
r1 a 0 1k tc1=0.01
.data d1 v1 temp
1 25
2 75
.enddata
.dc data=d1
.print dc i(r1) v(a)
.end
