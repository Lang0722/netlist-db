* pass_stat_unread
.subckt cell a b w=2
r1 a b 1k
.ends
v1 1 0 1
x1 1 0 cell w='2*agauss(1,0.1,3)'
.op
.end
