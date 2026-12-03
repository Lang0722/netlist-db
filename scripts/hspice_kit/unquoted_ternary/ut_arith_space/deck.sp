* ut_arith_space: arithmetic with spaces inside a part
.param a=1 b=2 c=3k d=4k
.param x = a < b ? c * 2 : d
.param y = a > b ? c : d * 2
.param z = a < b ? (c * 3) : d
v1 1 0 1
rx 1 0 x
ry 1 0 y
rz 1 0 z
.op
.end
