* ac_data_param: `.ac data=` with a parameter as the second column
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 hertz k
1k 1
2k 3
.enddata
.ac data=d1
.print ac vm(b)
.end
