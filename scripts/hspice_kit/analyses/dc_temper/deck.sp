* dc_temper: the temperature by the name `temper`
v1 a 0 1
r1 a 0 1k tc1=0.01
.dc temper 25 75 50
.print dc i(v1)
.end
