* subckt_unused: a subckt with no instance: are its lines in the circuit
.subckt s p
r1 p n 1k
r2 n 0 1k
.ends
.subckt t p
r1 p n 1k
r2 n 0 1k
.ends
v1 a 0 1
x1 a s
.op
.end
