* monte_firstrun_undefined: `firstrun=nosuch`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=2 firstrun=nosuch
.print dc v(a)
.end
