* ring_chain: two values of an X line that lead to a ring after them
.option parhier=local
.param w=1 l=2 u=7 t=9
.subckt s a b w=10 l=20 u=30 t=40
rw a b 'w*1k'
rl a b 'l*1k'
ru a b 'u*1k'
rt a b 't*1k'
.ends
v1 a 0 1
x1 a 0 s t='u' u='w' w='l' l='w'
.op
.end
