* ut2_subckt_nospace: a .subckt default and an X-line value with no space
.param a=1 b=2
.subckt cell n1 n2 k=a>b?1k:2k
rc n1 n2 k
.ends
v1 1 0 1
x1 1 0 cell
x2 1 0 cell k=a<b?5k:6k
.op
.end
