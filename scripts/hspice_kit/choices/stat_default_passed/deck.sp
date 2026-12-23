* stat_default_passed: the same, and the X line passes a value
.subckt s p k='agauss(1,0.1,3)'
r1 p 0 'k*1k'
.ends
v1 a 0 1
r0 a 0 1k
x1 a s k=2
.op
.end
