* pass_undef_unknown_name
.subckt cell a b w=2
r1 a b 'w*1k'
.ends
v1 1 0 1
x1 1 0 cell q='nope*2'
.op
.end
