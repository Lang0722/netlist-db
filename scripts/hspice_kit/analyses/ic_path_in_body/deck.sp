* ic_path_in_body: `v(x2.n)` in a body
.subckt in p
r1 p n 1k
r2 n 0 1k
c1 n 0 1n
.ends
.subckt s p
x2 p in
.ic v(x2.n)=0.1
.ends
v1 a 0 1
x1 a s
.tran 1n 2n
.op
.print tran v(x1.x2.n)
.end
