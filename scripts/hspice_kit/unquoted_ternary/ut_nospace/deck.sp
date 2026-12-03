* ut_nospace: unquoted conditionals with no spaces
.param a=1 b=2
.param x=a>b?1k:2k
.param y=a<b?3k:4k
.param q='a>b?5k:6k'
v1 1 0 1
rx 1 0 x
ry 1 0 y
rq 1 0 q
.op
.end
