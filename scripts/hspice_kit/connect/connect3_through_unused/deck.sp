* connect3_through_unused: .connect a zz, then .connect zz b, zz on no element: does a statement make zz a node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.connect a zz
.connect zz b
.option node
.op
.end
