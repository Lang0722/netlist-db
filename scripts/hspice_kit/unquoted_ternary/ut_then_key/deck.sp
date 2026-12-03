* ut_then_key: a key=value after an unquoted conditional on the same line
.param a=1 b=2
.param x=a<b?1k:2k y=3k
.param z = a < b ? 4k : 5k w=6k
v1 1 0 1
rx 1 0 x
ry 1 0 y
rz 1 0 z
rw 1 0 w
.op
.end
