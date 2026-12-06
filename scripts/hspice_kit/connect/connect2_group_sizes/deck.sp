* connect2_group_sizes: {a,b} and {c,d,e} joined by .connect a d: does the larger group's name stay (c) or the first name's group (a)?
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 d x 1k
r4 e x 1k
r5 x 0 1k
.connect a b
.connect c d
.connect e c
.connect a d
.option node
.op
.end
