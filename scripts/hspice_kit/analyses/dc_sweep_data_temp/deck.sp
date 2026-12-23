* dc_sweep_data_temp: `sweep data=` with `temp` as the second column
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
.data d1 k temp
1 25
1.5 75
.enddata
.dc v1 1 1 1 sweep data=d1
.print dc i(r1)
.end
