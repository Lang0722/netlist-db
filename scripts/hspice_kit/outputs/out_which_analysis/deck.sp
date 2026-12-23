* out_which_analysis: an output with no analysis word, at five places
.param k=1
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.print v(a)
.dc v1 1 2 1
.print v(b)
.tran 1n 2n
.op
.temp 25
.if (k == 2)
.dc v1 5 6 1
.endif
.print v(a,b)
.ac lin 1 1k 1k
.print i(r1)
.print dc i(r2)
.end
