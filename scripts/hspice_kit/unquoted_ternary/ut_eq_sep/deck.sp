* ut_eq_sep: == and >= against the = of key=value
.param a=1 b=1 c=3 d=1
.param x=a==b?1k:2k
.param y = a == b ? 3k : 4k
.param z = c >= d
v1 1 0 1
rx 1 0 x
ry 1 0 y
rz 1 0 'z*1k'
.op
.end
