* opt_x_line_two: an optimization function with two values on an X line
.subckt cell a b w=1k
r1 a b w
.ends
v1 1 0 1
x1 1 0 cell w=opt1(2k,1k)
.op
.end
