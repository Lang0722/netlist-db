* connect_unused_node: a node that no element line uses (.connect a zz)
.option node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.connect a zz
.op
.end
