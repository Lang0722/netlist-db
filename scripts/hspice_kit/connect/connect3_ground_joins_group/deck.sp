* connect3_ground_joins_group: .connect a b, then .connect 0 a: does the group keep a (ground replaced), or is it ground
v1 s 0 2
r1 s a 1k
r2 b 0 1k
.connect a b
.connect 0 a
.option node
.op
.end
