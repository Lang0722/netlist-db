* pulse_repeat: `R` after a PULSE in parentheses
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n) r
r1 a 0 1k
.tran 1n 5n
.print tran v(a)
.end
