* three_dc: three `.dc` lines
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 0 1 1
.dc v1 5 6 1
.dc v1 7 9 1
.print dc v(a)
.end
