* tran_data: `data=`
.param k=1
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 'k*1k'
c1 b 0 1p
.data d1 time v1
0 0
1n 1
2n 1
.enddata
.tran data=d1
.print tran v(b)
.end
