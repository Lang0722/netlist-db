* ut2_nested_then_paren: a conditional nested in the ? part, in parentheses, with no space
.param a=1 b=2 c=3 d=4
.param y=a<b?(c>d?4k:5k):6k
v1 1 0 1
ry 1 0 y
.op
.end
