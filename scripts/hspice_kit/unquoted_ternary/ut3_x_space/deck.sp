* ut3_x_space: an X-line value with spaces around the operators
.param a=1 b=2
.subckt cell n1 n2 k=1k
rc n1 n2 k
.ends
v1 1 0 1
x3 1 0 cell k = a > b ? 7k : 8k
.op
.end
