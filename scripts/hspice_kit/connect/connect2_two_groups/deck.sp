* connect2_two_groups: .connect a b, .connect c d, .connect b d: which name stays?
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 d x 1k
r4 x 0 1k
.connect a b
.connect c d
.connect b d
.option node
.op
.end
