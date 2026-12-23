* default_undef_replaced
.subckt cell a b w='nope*2'
r1 a b 'w*1k'
.ends
v1 1 0 1
x1 1 0 cell w=3
.op
.end
