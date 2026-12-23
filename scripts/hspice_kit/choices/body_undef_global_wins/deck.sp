* body_undef_global_wins
.param w=5
.subckt cell a b
.param w='nope*2'
r1 a b 'w*1k'
.ends
v1 1 0 1
x1 1 0 cell
.op
.end
