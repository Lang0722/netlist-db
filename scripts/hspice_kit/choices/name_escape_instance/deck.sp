* name_escape_instance: the node `x\[1\].n` of the instance `x[1]`
.subckt s p q
r1 p n 1k
r2 n q 1k
.ends
v1 a 0 1
x[1] a 0 s
r9 x\[1\].n 0 1k
.op
.end
