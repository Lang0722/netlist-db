* temp_undefined: `.temp` with a parameter that no line defines
v1 a 0 1
r1 a 0 1k
v2 b 0 'temper'
r2 b 0 1k
.temp nosuch
.dc v1 1 1 1
.print dc v(b)
.end
