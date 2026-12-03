* ut_plus_line: an unquoted conditional that goes on on a + line
.param a=1 b=2
.param x = a < b ?
+ 1k : 2k
.param y=a<b?3k
+ :4k
v1 1 0 1
rx 1 0 x
ry 1 0 y
.op
.end
