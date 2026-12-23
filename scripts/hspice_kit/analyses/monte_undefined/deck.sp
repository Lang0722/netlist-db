* monte_undefined: `monte=nosuch`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=nosuch
.print dc v(a)
.end
