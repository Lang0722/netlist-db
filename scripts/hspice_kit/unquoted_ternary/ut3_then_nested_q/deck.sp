* ut3_then_nested_q: a conditional with no comparison nested in the ? part, with no space
.param a=1 b=2 c=1
.param y=a<b?c?4k:5k:6k
v1 1 0 1
ry 1 0 y
.op
.end
