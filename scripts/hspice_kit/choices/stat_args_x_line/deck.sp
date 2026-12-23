* stat_args_x_line: a value of an X line with blanks
.subckt cell a b w=1k
r1 a b w
.ends
v1 1 0 1
x1 1 0 cell w=agauss(2k 0.1 3)
.op
.end
