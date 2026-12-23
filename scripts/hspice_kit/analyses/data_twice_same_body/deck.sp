* data_twice_same_body: two `.data` blocks of one name in one body
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.subckt s p
r9 p 0 1k
.data d1 k
1
2
.enddata
.data d1 k
3
4
.enddata
.ends
x1 a s
.dc data=d1
.print dc i(r1)
.end
