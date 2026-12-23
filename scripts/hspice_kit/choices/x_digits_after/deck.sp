* x_digits_after: digits after the scale in a value of an X line: `k=4k7`
v1 a 0 1
.subckt cell a b k=1
r1 a b k
.ends
x1 a 0 cell k=4k7
.op
.end
