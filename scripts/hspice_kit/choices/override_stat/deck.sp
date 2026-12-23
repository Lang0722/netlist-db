* override_stat: a statistical function in an override
.subckt s p w=1
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s w='agauss(2,0.1,3)'
.op
.end
