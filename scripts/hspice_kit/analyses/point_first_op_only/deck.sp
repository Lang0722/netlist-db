* point_first_op_only: the same, the sweep is only in a `.data` block
.subckt s p k=9
r1 p 0 'k*1k+1k'
.ends
v1 a 0 1
x1 a s k=8
.data d1 k
3
4
.enddata
.op
.end
