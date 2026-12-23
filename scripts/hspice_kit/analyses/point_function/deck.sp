* point_function: a `.param` function that reads the parameter
.param k=1
.param f(x)='x*k'
v1 a 0 1
r1 a 0 'f(1k)'
.dc k 1 2 1
.print dc i(r1)
.end
