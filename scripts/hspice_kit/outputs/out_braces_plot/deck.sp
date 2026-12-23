* out_braces_plot: .plot tran v(a) v({b})
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.plot tran v(a) v({b})
.print tran v(a)
.end
