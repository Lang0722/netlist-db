* monte_param: a count of runs that is a parameter
.param n=2 k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=n
.print dc i(r1)
.end
