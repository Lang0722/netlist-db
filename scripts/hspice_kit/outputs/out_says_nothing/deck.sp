* out_says_nothing: what HSPICE passes over in an output line
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.print tran v(a)(0,5) 1 v(b) (0 5) v(a)-v(b)
.print tran v(b)*v(a) v(a)
.probe tran v(*) level=1 filter='x*'
.end
