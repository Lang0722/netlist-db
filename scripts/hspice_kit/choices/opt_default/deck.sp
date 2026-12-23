* opt_default: as a default of a `.subckt` line
.subckt cell a b w=opt1(2k,1k,3k)
r1 a b w
.ends
v1 1 0 1
x1 1 0 cell
.op
.end
