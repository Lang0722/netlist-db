* rn_backslash: a `\` in the names of nodes and of an element, as tools write names of Verilog
.subckt sub a b
r1 a b 1k
.ends
v1 u.gen\[6\].b 0 1
x1 u.gen\[6\].b out sub
r\[2\] out 0 1k
r3 \$93 0 1k
v2 \$93 0 2
.op
.end
