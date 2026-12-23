* rn_control: a `.control` block of ngspice before the end of the deck
v1 a 0 1
r1 a 0 1k
.op
.control
run
print v(a)
.endc
r2 a 0 2k
.end
