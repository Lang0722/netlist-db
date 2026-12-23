* point_ac_data_first_param: `.ac data=`, whose first column is the frequency, is a parameter that a resistor uses
.param k=1 q=1
v1 a 0 1 ac 1
r1 a 0 'k*1k'
r2 a 0 'q*1k'
.data d1 k q
10 2
20 4
.enddata
.ac data=d1
.op
.print ac i(r1) i(r2)
.end
