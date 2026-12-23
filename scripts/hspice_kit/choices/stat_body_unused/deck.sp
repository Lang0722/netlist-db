* stat_body_unused: the same in a subckt with no instance
.subckt s p
.param k='agauss(1,0.1,3)'
r1 p 0 'k*1k'
.ends
v1 a 0 1
r0 a 0 1k
* no instance
.op
.end
