* ac_data_sweep: `.ac data=`, then a sweep of a parameter
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
r2 b 0 1k
.data d1 hertz
1k
2k
.enddata
.ac data=d1 sweep k 1 3 2
.print ac vm(b)
.end
