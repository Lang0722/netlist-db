* connect_same_node: .connect a a: an error, a warning, or nothing
.option node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.connect a a
.op
.end
