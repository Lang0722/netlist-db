* dc_data_unknown: `data=` with a name that no `.data` line has
v1 a 0 1
r1 a 0 1k
.dc data=nosuch
.print dc v(a)
.end
