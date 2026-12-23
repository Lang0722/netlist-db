* dc_two_data: two variables, then `sweep data=`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.data d1 k
1
2
.enddata
.dc v1 1 2 1 v2 5 6 1 sweep data=d1
.print dc i(r1) v(b)
.end
