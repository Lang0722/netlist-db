* pass_undef_unused_cell
.subckt cell a b w=2
r1 a b 1k
.ends
.subckt out a b
x1 a b cell w='nope*2'
r2 a b 1k
.ends
v1 1 0 1
r3 1 0 1k
.op
.end
