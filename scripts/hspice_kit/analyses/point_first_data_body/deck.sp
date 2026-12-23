* point_first_data_body: a `.data` block in a body
v1 a 0 1
r1 a 0 'k*1k+1k'
.subckt s p
r2 p 0 1k
.data d1 k
4
5
.enddata
.ends
x1 a s
.op
.end
