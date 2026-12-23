* data_temper: a column `temper` of `.data`
v1 a 0 1
r1 a 0 1k tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.data d1 temper
50
75
.enddata
.dc data=d1
.print dc i(r1) v(b)
.end
