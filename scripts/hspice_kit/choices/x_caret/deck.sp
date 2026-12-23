* x_caret: a power with no quotes in a value of an X line: `k=2^3`
v1 a 0 1
.subckt cell a b k=1
r1 a b k
.ends
x1 a 0 cell k=2^3
.op
.end
