* opt_in_body: in a subckt
.subckt cell a b
.param w=opt1(2k,1k,3k)
r1 a b w
.ends
v1 1 0 1
x1 1 0 cell
.op
.end
