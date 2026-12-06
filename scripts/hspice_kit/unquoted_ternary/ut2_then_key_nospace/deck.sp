* ut2_then_key_nospace: a key=value after a conditional with no space
.param a=1 b=2
.param x=a<b?1k:2k y=3k
v1 1 0 1
rx 1 0 x
ry 1 0 y
.op
.end
