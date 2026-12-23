* ring_lead_undefined: a value that leads to a ring and has no value above
.option parhier=local
.param l=2
.subckt s a b w=10 l=20 u=30 t=40 q=50 p=60
rw a b 'w*1k'
rl a b 'l*1k'
ru a b 'u*1k'
rt a b 't*1k'
rq a b 'q*1k'
rp a b 'p*1k'
.ends
v1 a 0 1
x1 a 0 s u='w' w='l' l='w'
.op
.end
