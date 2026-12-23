* monte_firstrun_fraction: `firstrun=2.7`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=2 firstrun=2.7
.print dc v(a)
.end
