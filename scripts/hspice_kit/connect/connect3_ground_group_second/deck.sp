* connect3_ground_group_second: .connect 0 a, then .connect b a: b joins the group of ground
v1 s 0 2
r1 s a 1k
r2 s b 1k
r3 s 0 1k
.connect 0 a
.connect b a
.option node
.op
.end
