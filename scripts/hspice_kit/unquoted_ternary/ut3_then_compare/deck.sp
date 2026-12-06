* ut3_then_compare: a comparison with no ? in the ? part, with no space
.param a=1 b=2 c=4 d=3
.param y=a<b?c>d:6
v1 1 0 1
ry 1 0 'y*1k+1k'
.op
.end
