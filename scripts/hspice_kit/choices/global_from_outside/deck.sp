* global_from_outside: is `x1.vdd` the global node `vdd`
.global vdd
.subckt s p
r1 p vdd 1k
.ends
v1 vdd 0 1
x1 0 s
r2 x1.vdd 0 1k
r3 x1.vdd 0 1k
.op
.end
