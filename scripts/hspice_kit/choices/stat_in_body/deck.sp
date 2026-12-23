* stat_in_body: `.param k=agauss(1,0.1,3)` in a body
.subckt s p
.param k=agauss(1,0.1,3)
r1 p 0 'k*1k'
.ends
v1 a 0 1
x1 a s
.op
.end
