* eff_func_stat_body: a function with a statistical function in a body, and that no text calls
.subckt cell a b w=2
.param f(x)='agauss(x,0.1,3)'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
x1 1 0 cell
.op
.end
