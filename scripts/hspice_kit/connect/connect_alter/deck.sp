* connect_alter: a .connect in an .alter block: the first run has both nodes, the second one node (v(1) not printed, v(cc) is)
.option node
v1 1 0 2
r1 1 0 1k
r2 cc x 1k
r3 x 0 1k
.dc v1 2 2 1
.print dc v(1) v(cc) v(x)
.alter
.connect cc 1
.end
