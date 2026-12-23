* out_par_unknown_function: par of a function that nothing defines
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.tran 1n 2n
.print tran x=par('nosuch(v(a))') v(a)
.end
