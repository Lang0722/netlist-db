* stat_args_default: a default of a `.subckt` line with blanks
.subckt cell a b w=agauss(2k 0.1 3)
r1 a b w
.ends
v1 1 0 1
x1 1 0 cell
.op
.end
