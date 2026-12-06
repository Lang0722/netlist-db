* connect2_groups_rev: {a,b} then {c,d}, joined by .connect d b: does the first name's group stay (c), or the older group (a)?
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 d x 1k
r4 x 0 1k
.connect a b
.connect c d
.connect d b
.option node
.op
.end
