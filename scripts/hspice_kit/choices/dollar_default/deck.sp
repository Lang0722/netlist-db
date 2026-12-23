* dollar_default: a `$` in quotes in a `.subckt` default
.subckt s p w='1 $ c'
r1 p 0 'w*1k'
.ends
v1 a 0 1
x1 a s
.op
.end
