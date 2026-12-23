* pulse_braces: `{x}` in a PULSE
.param x=1
v1 a 0 pulse(0 {x} 1n 1n 1n 3n 10n)
r1 a 0 1k
.tran 1n 5n
.print tran v(a)
.end
