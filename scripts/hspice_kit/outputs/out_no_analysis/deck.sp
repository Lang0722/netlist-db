* out_no_analysis: an output and a measure with no analysis word, before the only analysis, an .ac
v1 a 0 ac 1
r1 a 0 1k
.print v(a)
.meas m1 max v(a)
.ac lin 1 1k 1k
.print ac vm(a)
.end
