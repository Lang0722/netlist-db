* ic_named_no_node: `subckt=s` for a node that `s` does not have
.subckt s p
r1 p n 1k
r2 n 0 1k
.ends
v1 a 0 1
x1 a s
.ic v(zz)=0.4 subckt=s
.op
.end
