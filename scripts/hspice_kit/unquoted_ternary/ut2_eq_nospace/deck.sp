* ut2_eq_nospace: == with no space after the = of key=value
.param a=1 b=1
.param x=a==b?1k:2k
v1 1 0 1
rx 1 0 x
.op
.end
