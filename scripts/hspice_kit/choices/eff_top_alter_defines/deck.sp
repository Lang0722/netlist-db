* eff_top_alter_defines: a top-level `.param` reads a name that only the `.alter` run defines
v1 1 0 1
r0 1 0 1k
.param z='k*2'
.op
.alter
.param k=3
.end
