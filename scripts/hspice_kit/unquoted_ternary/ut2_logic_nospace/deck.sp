* ut2_logic_nospace: the lines of ut_logic_ops that have no space, alone
.param a=1 b=2 z0=0
.param an=a<b&&b>a?1k:2k
.param o=a>b||b>a?3k:4k
.param n=!z0?5k:6k
v1 1 0 1
ran 1 0 an
ro 1 0 o
rn 1 0 n
.op
.end
