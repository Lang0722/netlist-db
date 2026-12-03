* ut_nested: nested unquoted conditionals
.param a=1 b=2 c=3 d=4
.param x=a>b?1k:c<d?2k:3k
.param y=a<b?c>d?4k:5k:6k
.param z = a > b ? 1k : c > d ? 2k : 7k
v1 1 0 1
rx 1 0 x
ry 1 0 y
rz 1 0 z
.op
.end
