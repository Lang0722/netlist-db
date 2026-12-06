* ut2_nested_else: a conditional nested in the : part, with no space
.param a=1 b=2 c=3 d=4
.param x=a>b?1k:c<d?2k:3k
v1 1 0 1
rx 1 0 x
.op
.end
