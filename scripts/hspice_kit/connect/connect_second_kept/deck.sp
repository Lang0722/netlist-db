* connect_second_kept: .connect a b, then .connect c b: which name stays
.option node
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 x 0 1k
.connect a b
.connect c b
.op
.end
