* out_plot_syntax: .plot tran v(a)+v(b), a syntax error
v1 a 0 1
r1 a b 1k
r2 b 0 1k
.tran 1n 2n
.plot tran v(a)+v(b)
.print tran v(a)
.end
