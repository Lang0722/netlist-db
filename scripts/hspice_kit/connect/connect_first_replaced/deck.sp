* connect_first_replaced: .connect a b, then .connect c a: which name stays
.option node
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 x 0 1k
.connect a b
.connect c a
.op
.end
