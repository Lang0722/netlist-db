* out_ac_words: the words that are an output of an .ac, in a .print tran
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.print tran v(a) hertz onoise inoise rn y zin zin1 zout yin yout hd2 hd3 sim2 dim2 dim3
+ s11 y12 z21 h22 v(b)
.end
