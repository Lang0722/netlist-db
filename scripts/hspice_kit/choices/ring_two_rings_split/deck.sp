* ring_two_rings_split: a value between two rings: the first ring is computed, the second not
.option parhier=local
.param w=1 l=2 u=7 t=9 q=100 p=200
.subckt s a b w=10 l=20 u=30 t=40 q=50 p=60
rw a b 'w*1k'
rl a b 'l*1k'
ru a b 'u*1k'
rt a b 't*1k'
rq a b 'q*1k'
rp a b 'p*1k'
.ends
v1 a 0 1
x1 a 0 s w='l' l='w' u='w+p' p='q' q='p'
.op
.end
