* pass_ring_unread
.option parhier=local
.subckt cell a b w=2 l=3
r1 a b 1k
.ends
v1 1 0 1
x1 1 0 cell w='l' l='w'
.op
.end
