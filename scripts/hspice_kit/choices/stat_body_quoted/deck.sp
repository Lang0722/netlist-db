* stat_body_quoted: a body `.param` with a statistical function in quotes
.subckt s p
.param k='agauss(1,0.1,3)'
r1 p 0 'k*1k'
.ends
v1 a 0 1
r0 a 0 1k
x1 a s
.op
.end
