* ut2_space_around_eq: spaces around the = of key=value only
.param a=1 b=2
.param x = a<b?1k:2k
v1 1 0 1
rx 1 0 x
.op
.end
