* ut_paren_cond: a condition in parentheses, and a call in a part
.param a=1 b=2
.param x=(a>b)?1k:2k
.param y = (a < b) ? 3k : 4k
.param z=a<b?max(5k,1k):6k
v1 1 0 1
rx 1 0 x
ry 1 0 y
rz 1 0 z
.op
.end
