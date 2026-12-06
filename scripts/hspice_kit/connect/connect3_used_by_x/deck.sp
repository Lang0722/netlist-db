* connect3_used_by_x: .connect a b, with b on an X line only: does an X line use a node
.subckt s p
r1 p 0 1k
.ends
v1 a 0 2
r0 a 0 1k
x1 b s
.connect a b
.option node
.op
.end
