* data_twice: two `.data` blocks with one name
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
2
.enddata
.data d1 k
4
5
.enddata
.dc data=d1
.print dc i(r1)
.end
