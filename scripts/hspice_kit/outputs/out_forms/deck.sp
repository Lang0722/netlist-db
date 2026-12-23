* out_forms: the forms of an output that HSPICE reads
.param k=2
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.print tran v ( a , b ),v(a b)v('a') V(B)
+ power, y=par('v(a)*2') z = 'v(b)' w=v(b) par(k)
* a comment between two + lines
+ -i(v1) deriv('v(a)') integ('v(a)') p(r1)*2 v(b)
.end
