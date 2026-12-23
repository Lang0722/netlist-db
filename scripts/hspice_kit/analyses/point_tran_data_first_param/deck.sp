* point_tran_data_first_param: `.tran data=`, whose first column is the time, is a parameter that a resistor uses
.param k=1 q=1
v1 a 0 1
r1 a 0 'k*1k'
r2 a 0 'q*1k'
.data d1 k q
0 2
1n 4
2n 5
.enddata
.tran data=d1
.op
.print tran i(r1) i(r2)
.end
