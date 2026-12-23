* data_twice_bodies: two `.data` blocks of one name in two bodies
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.subckt s p
r9 p 0 1k
.data d1 k
3
4
.enddata
.ends
.subckt q p
r9 p 0 1k
.data d1 k
1
2
.enddata
.ends
x1 a s
x2 a q
.dc data=d1
.print dc i(r1)
.end
