* out_short_forms: .pri .prin .pro .prob .pl .gr
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.pri tran v(a)
.prin tran v(b)
.pro tran v(a)
.prob tran v(b)
.pl tran v(a)
.gr tran v(b)
.end
