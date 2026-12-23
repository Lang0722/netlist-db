* stat_override_bare: an X-line value that is a statistical function
.subckt s p k=1
r1 p 0 'k*1k'
.ends
v1 a 0 1
r0 a 0 1k
x1 a s k=agauss(1,0.1,3)
.op
.end
