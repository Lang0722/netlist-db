* ring_f_same_arg
.option parhier=local
.param f(x)='x*2' g(x)='x+w'
.param w=1 l=2 u=7 t=9 q=100
.subckt cell a b w=11 l=12 u=13 t=14 q=15
rw a b w
rl a b l
ru a b u
rt a b t
.ends
v1 1 0 1
x1 1 0 cell u='f(l)+f(w)' w='f(l)' l='f(w)' t='f(l)+f(w)+f(u)'
.op
.end
