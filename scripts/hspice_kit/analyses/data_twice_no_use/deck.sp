* data_twice_no_use: two `.data` blocks of one name that no line uses
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.enddata
.data d1 k
3
4
.enddata
.op
.end
