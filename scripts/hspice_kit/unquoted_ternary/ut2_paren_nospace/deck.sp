* ut2_paren_nospace: the lines of ut_paren_cond that have no space, alone
.param a=1 b=2
.param x=(a>b)?1k:2k
.param z=a<b?max(5k,1k):6k
v1 1 0 1
rx 1 0 x
rz 1 0 z
.op
.end
