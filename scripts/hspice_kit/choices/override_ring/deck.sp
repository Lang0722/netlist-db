* override_ring: overrides that lead back to one another, not to the first one
.param w=1 l=2 u=7
.option parhier=local
.subckt s p u=1 w=3 l=4
r1 p 0 'u*1k'
r2 p 0 'w*1k'
r3 p 0 'l*1k'
.ends
v1 a 0 1
x1 a s u='w' w='l' l='w'
.op
.end
