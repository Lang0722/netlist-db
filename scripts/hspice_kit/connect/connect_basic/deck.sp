* connect_basic: does .connect a b join a and b, and which name stays
.option node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.connect a b
.op
.end
