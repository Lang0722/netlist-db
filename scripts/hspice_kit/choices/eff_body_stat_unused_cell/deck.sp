* eff_body_stat_unused_cell: a statistical function in an expression in a subckt that nothing calls
.subckt other a b
.param z='2*agauss(1,0.1,3)'
r1 a b 1k
.ends
v1 1 0 1
r0 1 0 1k
.op
.end
