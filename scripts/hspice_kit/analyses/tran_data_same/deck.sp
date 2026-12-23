* tran_data_same: `.tran data=` with one time twice
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.data d1 time
0
1n
1n
2n
.enddata
.tran data=d1
.print tran v(b)
.end
