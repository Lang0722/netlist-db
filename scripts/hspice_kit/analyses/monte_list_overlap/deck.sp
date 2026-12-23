* monte_list_overlap: `monte=list(1:3 2)`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=list(1:3 2)
.print dc v(a)
.end
