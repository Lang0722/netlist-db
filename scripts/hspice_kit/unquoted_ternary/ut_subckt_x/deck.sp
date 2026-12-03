* ut_subckt_x: unquoted conditionals in a .subckt default and on X lines
.param a=1 b=2
.subckt cell n1 n2 k=a>b?1k:2k
rc n1 n2 k
.ends
.subckt cell2 n1 n2 k = a < b ? 3k : 4k
rc n1 n2 k
.ends
v1 1 0 1
x1 1 0 cell
x2 1 0 cell k=a<b?5k:6k
x3 1 0 cell k = a > b ? 7k : 8k
x4 1 0 cell2
.op
.end
